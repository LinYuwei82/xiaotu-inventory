// 采购域报表：采购明细（含流式导出）、按供应商/商品汇总与明细合计。

#include "report_internal.h"

#include "xiaotu/db.h"
#include "xiaotu/report_service.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace xiaotu {
namespace {

struct PurchaseBatch {
  std::vector<PurchaseDetailRow> rows;
  std::int64_t last_line_id = 0;
};

PurchaseBatch read_purchase_batch(Db& db, const ReportFilter& filter, std::int64_t limit,
                                  std::int64_t offset, const std::string& cursor_date,
                                  const std::string& cursor_doc_no,
                                  std::int64_t cursor_line_id, bool has_cursor) {
  PurchaseBatch batch;
  db.read([&](Conn& conn) {
    Stmt stmt(conn,
              "SELECT h.doc_date, h.doc_no, h.doc_type,"
              " COALESCE(NULLIF(s.name, ''), NULLIF(h.customer, ''), '未指定供应商'),"
              " h.partner_id,"
              " l.item_id, i.code, i.name, i.spec, i.unit, w.name,"
              " l.qty, l.price_cents, l.amount_cents, l.id"
              " FROM doc_header h"
              " JOIN doc_line l ON l.doc_id = h.id"
              " JOIN item i ON i.id = l.item_id"
              " JOIN warehouse w ON w.id = h.warehouse_id"
              " LEFT JOIN supplier s ON s.id = h.partner_id"
              " WHERE h.doc_type IN ('PUR_IN', 'PUR_RET') AND h.status = 'APPROVED'"
              "   AND (? = '' OR h.doc_date >= ?)"
              "   AND (? = '' OR h.doc_date <= ?)"
              "   AND (? = 0 OR h.partner_id = ?)"
              "   AND (? = 0 OR l.item_id = ?)"
              "   AND (? = 0 OR h.warehouse_id = ?)"
              "   AND (? = 0 OR h.doc_date > ?"
              "        OR (h.doc_date = ? AND (h.doc_no > ?"
              "            OR (h.doc_no = ? AND l.id > ?))))"
              " ORDER BY h.doc_date, h.doc_no, l.id"
              " LIMIT ? OFFSET ?;");
    stmt.bind(1, filter.from)
        .bind(2, filter.from)
        .bind(3, filter.to)
        .bind(4, filter.to)
        .bind(5, filter.supplier_id)
        .bind(6, filter.supplier_id)
        .bind(7, filter.item_id)
        .bind(8, filter.item_id)
        .bind(9, filter.warehouse_id)
        .bind(10, filter.warehouse_id)
        .bind(11, has_cursor ? std::int64_t{1} : std::int64_t{0})
        .bind(12, cursor_date)
        .bind(13, cursor_date)
        .bind(14, cursor_doc_no)
        .bind(15, cursor_doc_no)
        .bind(16, cursor_line_id)
        .bind(17, limit)
        .bind(18, static_cast<std::int64_t>(offset));
    while (stmt.step()) {
      batch.rows.push_back(report_internal::map_purchase_row(stmt));
      batch.last_line_id = stmt.i64(14);
    }
  });
  return batch;
}

}  // namespace

std::vector<PurchaseDetailRow> PurchaseReportService::purchase_detail(const ReportFilter& filter) const {
  std::vector<PurchaseDetailRow> rows;
  db_.read([&](Conn& conn) {
    rows = report_internal::load_purchase_rows(conn, filter, filter.limit);
  });
  return rows;
}

bool PurchaseReportService::stream_purchase_detail(
    const ReportFilter& filter,
    const std::function<bool(const PurchaseDetailRow&)>& sink) const {
  // 键集分页：(doc_date, doc_no, l.id) 递增，逐批短读后释放读连接再写出。
  std::int64_t remaining = filter.limit > 0 ? static_cast<std::int64_t>(filter.limit) : -1;
  std::int64_t offset = filter.offset;
  std::string cursor_date;
  std::string cursor_doc_no;
  std::int64_t cursor_line_id = 0;
  bool has_cursor = false;
  while (remaining != 0) {
    const std::int64_t batch_limit =
        remaining < 0 ? report_internal::kStreamBatchRows
                      : std::min(remaining, report_internal::kStreamBatchRows);
    PurchaseBatch batch = read_purchase_batch(
        db_, filter, batch_limit, offset, cursor_date, cursor_doc_no, cursor_line_id, has_cursor);
    if (batch.rows.empty()) {
      break;
    }
    for (const auto& row : batch.rows) {
      if (!sink(row)) {
        return false;
      }
    }
    cursor_date = batch.rows.back().date;
    cursor_doc_no = batch.rows.back().doc_no;
    cursor_line_id = batch.last_line_id;
    has_cursor = true;
    offset = 0;  // 偏移只作用于首批
    if (remaining > 0) {
      remaining -= static_cast<std::int64_t>(batch.rows.size());
    }
    if (static_cast<std::int64_t>(batch.rows.size()) < batch_limit) {
      break;
    }
  }
  return true;
}

std::vector<PurchaseSupplierSummaryRow> PurchaseReportService::purchase_summary_by_supplier(
    const ReportFilter& filter) const {
  // 汇总需要全部明细，不受分页 limit 影响；键 = 供应商名称 + ID，天然按名称升序。
  std::map<std::string, PurchaseSupplierSummaryRow> grouped;
  db_.read([&](Conn& conn) {
    for (const auto& row : report_internal::load_purchase_rows(conn, filter, 0)) {
      const std::string key = row.supplier + '\x1f' + std::to_string(row.partner_id);
      auto& summary = grouped[key];
      summary.partner_id = row.partner_id;
      summary.supplier = row.supplier;
      summary.qty += row.qty;
      summary.amount_cents += row.amount_cents;
      if (row.kind == "采购入库") {
        summary.in_qty += row.qty;
        summary.in_amount_cents += row.amount_cents;
      } else {
        summary.return_amount_cents += -row.amount_cents;
      }
    }
  });
  std::vector<PurchaseSupplierSummaryRow> rows;
  rows.reserve(grouped.size());
  for (auto& [key, summary] : grouped) {
    summary.has_inbound = summary.in_qty > 0;
    // 入库均价只用入库行，退货不参与；无入库时保持 0 并由 has_inbound 提示显示「—」。
    summary.avg_price_cents = summary.has_inbound
                                  ? report_internal::avg_price_cents(summary.in_qty,
                                                                     summary.in_amount_cents)
                                  : 0;
    rows.push_back(std::move(summary));
  }
  return rows;
}

std::vector<PurchaseItemSummaryRow> PurchaseReportService::purchase_summary_by_item(
    const ReportFilter& filter) const {
  // 键 = 商品编码 + ID，按商品编码升序输出。
  std::map<std::string, PurchaseItemSummaryRow> grouped;
  db_.read([&](Conn& conn) {
    for (const auto& row : report_internal::load_purchase_rows(conn, filter, 0)) {
      const std::string key = row.item_code + '\x1f' + std::to_string(row.item_id);
      auto& summary = grouped[key];
      summary.item_id = row.item_id;
      summary.item_code = row.item_code;
      summary.item_name = row.item_name;
      summary.spec = row.spec;
      summary.unit = row.unit;
      summary.qty += row.qty;
      summary.amount_cents += row.amount_cents;
      if (row.kind == "采购入库") {
        summary.in_qty += row.qty;
        summary.in_amount_cents += row.amount_cents;
      } else {
        summary.return_amount_cents += -row.amount_cents;
      }
    }
  });
  std::vector<PurchaseItemSummaryRow> rows;
  rows.reserve(grouped.size());
  for (auto& [key, summary] : grouped) {
    summary.has_inbound = summary.in_qty > 0;
    summary.avg_price_cents = summary.has_inbound
                                  ? report_internal::avg_price_cents(summary.in_qty,
                                                                     summary.in_amount_cents)
                                  : 0;
    rows.push_back(std::move(summary));
  }
  return rows;
}

PurchaseSummaryTotals PurchaseReportService::purchase_summary_totals(const ReportFilter& filter) const {
  PurchaseSummaryTotals totals;
  db_.read([&](Conn& conn) {
    for (const auto& row : report_internal::load_purchase_rows(conn, filter, 0)) {
      totals.qty += row.qty;
      totals.amount_cents += row.amount_cents;
      if (row.kind == "采购入库") {
        totals.in_qty += row.qty;
        totals.in_amount_cents += row.amount_cents;
      } else {
        totals.return_amount_cents += -row.amount_cents;
      }
    }
  });
  totals.has_inbound = totals.in_qty > 0;
  totals.avg_price_cents =
      totals.has_inbound
          ? report_internal::avg_price_cents(totals.in_qty, totals.in_amount_cents)
          : 0;
  return totals;
}

ReportTotals PurchaseReportService::purchase_detail_totals(const ReportFilter& filter) const {
  // 直接在库里聚合，避免导出时把全表明细读进内存；口径与 load_purchase_rows 一致
  // （退货数量与金额取负、同样的关联与筛选）。合计按全量算，不受分页 offset 影响。
  ReportTotals totals;
  db_.read([&](Conn& conn) {
    Stmt stmt(conn,
              "SELECT COUNT(*),"
              " COALESCE(SUM(CASE WHEN h.doc_type = 'PUR_RET' THEN -l.qty ELSE l.qty END), 0),"
              " COALESCE(SUM(CASE WHEN h.doc_type = 'PUR_RET' THEN -l.amount_cents"
              "                   ELSE l.amount_cents END), 0)"
              " FROM doc_header h"
              " JOIN doc_line l ON l.doc_id = h.id"
              " JOIN item i ON i.id = l.item_id"
              " JOIN warehouse w ON w.id = h.warehouse_id"
              " LEFT JOIN supplier s ON s.id = h.partner_id"
              " WHERE h.doc_type IN ('PUR_IN', 'PUR_RET') AND h.status = 'APPROVED'"
              "   AND (? = '' OR h.doc_date >= ?)"
              "   AND (? = '' OR h.doc_date <= ?)"
              "   AND (? = 0 OR h.partner_id = ?)"
              "   AND (? = 0 OR l.item_id = ?)"
              "   AND (? = 0 OR h.warehouse_id = ?);");
    stmt.bind(1, filter.from)
        .bind(2, filter.from)
        .bind(3, filter.to)
        .bind(4, filter.to)
        .bind(5, filter.supplier_id)
        .bind(6, filter.supplier_id)
        .bind(7, filter.item_id)
        .bind(8, filter.item_id)
        .bind(9, filter.warehouse_id)
        .bind(10, filter.warehouse_id);
    if (stmt.step()) {
      totals.rows = stmt.i64(0);
      totals.qty = stmt.i64(1);
      totals.amount_cents = stmt.i64(2);
    }
  });
  return totals;
}

}  // namespace xiaotu
