// 库存域报表：库存流水、进销存汇总、其他出入库汇总与流水合计。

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

struct LedgerBatch {
  std::vector<LedgerDetailRow> rows;
  std::int64_t last_id = 0;
};

LedgerBatch read_ledger_batch(Db& db, const ReportFilter& filter, std::int64_t limit,
                              std::int64_t offset, std::int64_t last_id, bool has_cursor) {
  LedgerBatch batch;
  db.read([&](Conn& conn) {
    Stmt stmt(conn,
              "SELECT l.id, l.biz_time, l.biz_type, h.doc_no, h.doc_date, i.code, i.name,"
              " w.name, l.qty, l.amount_cents, COALESCE(h.biz_category, '')"
              " FROM stock_ledger l"
              " JOIN doc_header h ON h.id = l.doc_id"
              " JOIN item i ON i.id = l.item_id"
              " JOIN warehouse w ON w.id = l.warehouse_id"
              " WHERE (? = '' OR substr(l.biz_time, 1, 10) >= ?)"
              "   AND (? = '' OR substr(l.biz_time, 1, 10) <= ?)"
              "   AND (? = 0 OR l.item_id = ?)"
              "   AND (? = 0 OR l.warehouse_id = ?)"
              "   AND (? = 0 OR l.qty * ? > 0)"
              "   AND (? = '' OR COALESCE(h.biz_category, '') = ?)"
              "   AND (? = 0 OR l.id < ?)"
              " ORDER BY l.id DESC LIMIT ? OFFSET ?;");
    stmt.bind(1, filter.from)
        .bind(2, filter.from)
        .bind(3, filter.to)
        .bind(4, filter.to)
        .bind(5, filter.item_id)
        .bind(6, filter.item_id)
        .bind(7, filter.warehouse_id)
        .bind(8, filter.warehouse_id)
        .bind(9, static_cast<std::int64_t>(filter.qty_direction))
        .bind(10, static_cast<std::int64_t>(filter.qty_direction))
        .bind(11, filter.biz_category)
        .bind(12, filter.biz_category)
        .bind(13, has_cursor ? std::int64_t{1} : std::int64_t{0})
        .bind(14, last_id)
        .bind(15, limit)
        .bind(16, static_cast<std::int64_t>(offset));
    while (stmt.step()) {
      batch.rows.push_back(report_internal::map_ledger_row(stmt));
      batch.last_id = stmt.i64(0);
    }
  });
  return batch;
}

}  // namespace

bool StockReportService::stream_stock_ledger(
    const ReportFilter& filter,
    const std::function<bool(const LedgerDetailRow&)>& sink) const {
  // 键集分页：按 l.id 倒序逐批短读，批次之间释放读连接，慢速写出不占连接。
  std::int64_t remaining = filter.limit > 0 ? static_cast<std::int64_t>(filter.limit) : -1;
  std::int64_t offset = filter.offset;
  std::int64_t last_id = 0;
  bool has_cursor = false;
  while (remaining != 0) {
    const std::int64_t batch_limit =
        remaining < 0 ? report_internal::kStreamBatchRows
                      : std::min(remaining, report_internal::kStreamBatchRows);
    LedgerBatch batch = read_ledger_batch(db_, filter, batch_limit, offset, last_id, has_cursor);
    if (batch.rows.empty()) {
      break;
    }
    for (const auto& row : batch.rows) {
      if (!sink(row)) {
        return false;
      }
    }
    last_id = batch.last_id;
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

std::vector<LedgerDetailRow> StockReportService::stock_ledger(const ReportFilter& filter) const {
  std::vector<LedgerDetailRow> rows;
  stream_stock_ledger(filter, [&rows](const LedgerDetailRow& row) {
    rows.push_back(row);
    return true;
  });
  return rows;
}

std::vector<GoodsFlowRow> StockReportService::goods_flow(const ReportFilter& filter) const {
  const std::string from_start = filter.from.empty() ? std::string{} : filter.from + " 00:00:00";
  std::vector<GoodsFlowRow> rows;
  db_.read([&](Conn& conn) {
    Stmt stmt(conn,
              "SELECT item_id, item_code, item_name, unit, warehouse_code, warehouse_name,"
              " opening_qty, in_qty, out_qty, opening_qty + in_qty - out_qty AS closing_qty,"
              " in_amount_cents, out_amount_cents, adjust_amount_cents"
              " FROM ("
              "   SELECT i.id AS item_id, i.code AS item_code, i.name AS item_name,"
              "     i.unit, w.code AS warehouse_code, w.name AS warehouse_name,"
              "     SUM(CASE WHEN l.biz_time < ?1 THEN l.qty ELSE 0 END) AS opening_qty,"
              "     SUM(CASE WHEN l.biz_time >= ?1"
              "              AND (?2 = '' OR substr(l.biz_time, 1, 10) <= ?2)"
              "              AND l.qty > 0 THEN l.qty ELSE 0 END) AS in_qty,"
              "     SUM(CASE WHEN l.biz_time >= ?1"
              "              AND (?2 = '' OR substr(l.biz_time, 1, 10) <= ?2)"
              "              AND l.qty < 0 THEN -l.qty ELSE 0 END) AS out_qty,"
              "     SUM(CASE WHEN l.biz_time >= ?1"
              "              AND (?2 = '' OR substr(l.biz_time, 1, 10) <= ?2)"
              "              AND l.qty > 0 THEN l.amount_cents ELSE 0 END) AS in_amount_cents,"
              "     SUM(CASE WHEN l.biz_time >= ?1"
              "              AND (?2 = '' OR substr(l.biz_time, 1, 10) <= ?2)"
              "              AND l.qty < 0 THEN -l.amount_cents ELSE 0 END) AS out_amount_cents,"
              // 数量为 0、只动金额的流水单列「其他调整」，不并入收入/发出两侧。
              "     SUM(CASE WHEN l.biz_time >= ?1"
              "              AND (?2 = '' OR substr(l.biz_time, 1, 10) <= ?2)"
              "              AND l.qty = 0 THEN l.amount_cents ELSE 0 END) AS adjust_amount_cents"
              "   FROM stock_ledger l"
              "   JOIN item i ON i.id = l.item_id"
              "   JOIN warehouse w ON w.id = l.warehouse_id"
              "   WHERE (?3 = 0 OR l.warehouse_id = ?3)"
              "     AND (?4 = 0 OR l.item_id = ?4)"
              "   GROUP BY i.id, w.id"
              " ) t"
              " WHERE opening_qty <> 0 OR in_qty <> 0 OR out_qty <> 0"
              "    OR in_amount_cents <> 0 OR out_amount_cents <> 0 OR adjust_amount_cents <> 0"
              " ORDER BY item_code, warehouse_code;");
    // 我们的 Stmt 只支持位置绑定，这里重复绑定同一参数值。
    stmt.bind(1, from_start)
        .bind(2, filter.to)
        .bind(3, filter.warehouse_id)
        .bind(4, filter.item_id);
    while (stmt.step()) {
      GoodsFlowRow row;
      row.item_id = stmt.i64(0);
      row.item_code = stmt.text(1);
      row.item_name = stmt.text(2);
      row.unit = stmt.text(3);
      row.warehouse_code = stmt.text(4);
      row.warehouse_name = stmt.text(5);
      row.opening_qty = stmt.i64(6);
      row.in_qty = stmt.i64(7);
      row.out_qty = stmt.i64(8);
      row.closing_qty = stmt.i64(9);
      row.in_amount_cents = stmt.i64(10);
      row.out_amount_cents = stmt.i64(11);
      row.adjust_amount_cents = stmt.i64(12);
      rows.push_back(std::move(row));
    }
  });
  return rows;
}

std::vector<InventorySummaryRow> StockReportService::inventory_summary(
    const ReportFilter& filter) const {
  const std::string from_start = filter.from.empty() ? std::string{} : filter.from + " 00:00:00";
  std::vector<InventorySummaryRow> rows;
  db_.read([&](Conn& conn) {
    Stmt stmt(conn,
              "SELECT item_id, item_code, item_name, unit,"
              " opening_qty, in_qty, out_qty, opening_qty + in_qty - out_qty AS closing_qty,"
              " opening_amount, in_amount, out_amount, adjust_amount,"
              " opening_amount + in_amount - out_amount + adjust_amount AS closing_amount"
              " FROM ("
              "   SELECT i.id AS item_id, i.code AS item_code, i.name AS item_name, i.unit,"
              "     SUM(CASE WHEN l.biz_time < ?1 THEN l.qty ELSE 0 END) AS opening_qty,"
              "     SUM(CASE WHEN l.biz_time < ?1 THEN l.amount_cents ELSE 0 END) AS opening_amount,"
              "     SUM(CASE WHEN l.biz_time >= ?1"
              "              AND (?2 = '' OR substr(l.biz_time, 1, 10) <= ?2)"
              "              AND l.qty > 0 THEN l.qty ELSE 0 END) AS in_qty,"
              "     SUM(CASE WHEN l.biz_time >= ?1"
              "              AND (?2 = '' OR substr(l.biz_time, 1, 10) <= ?2)"
              "              AND l.qty > 0 THEN l.amount_cents ELSE 0 END) AS in_amount,"
              "     SUM(CASE WHEN l.biz_time >= ?1"
              "              AND (?2 = '' OR substr(l.biz_time, 1, 10) <= ?2)"
              "              AND l.qty < 0 THEN -l.qty ELSE 0 END) AS out_qty,"
              "     SUM(CASE WHEN l.biz_time >= ?1"
              "              AND (?2 = '' OR substr(l.biz_time, 1, 10) <= ?2)"
              "              AND l.qty < 0 THEN -l.amount_cents ELSE 0 END) AS out_amount,"
              // 数量为 0、只动金额的流水单列「其他调整」，期末金额要把这一侧加回来。
              "     SUM(CASE WHEN l.biz_time >= ?1"
              "              AND (?2 = '' OR substr(l.biz_time, 1, 10) <= ?2)"
              "              AND l.qty = 0 THEN l.amount_cents ELSE 0 END) AS adjust_amount"
              "   FROM stock_ledger l"
              "   JOIN item i ON i.id = l.item_id"
              "   WHERE (?3 = 0 OR l.warehouse_id = ?3)"
              "     AND (?4 = 0 OR l.item_id = ?4)"
              "   GROUP BY i.id"
              " ) t"
              " WHERE opening_qty <> 0 OR in_qty <> 0 OR out_qty <> 0"
              "    OR opening_amount <> 0 OR in_amount <> 0 OR out_amount <> 0"
              "    OR adjust_amount <> 0"
              " ORDER BY item_code;");
    stmt.bind(1, from_start)
        .bind(2, filter.to)
        .bind(3, filter.warehouse_id)
        .bind(4, filter.item_id);
    while (stmt.step()) {
      InventorySummaryRow row;
      row.item_id = stmt.i64(0);
      row.item_code = stmt.text(1);
      row.item_name = stmt.text(2);
      row.unit = stmt.text(3);
      row.opening_qty = stmt.i64(4);
      row.in_qty = stmt.i64(5);
      row.out_qty = stmt.i64(6);
      row.closing_qty = stmt.i64(7);
      row.opening_amount_cents = stmt.i64(8);
      row.in_amount_cents = stmt.i64(9);
      row.out_amount_cents = stmt.i64(10);
      row.adjust_amount_cents = stmt.i64(11);
      row.closing_amount_cents = stmt.i64(12);
      rows.push_back(std::move(row));
    }
  });
  return rows;
}

std::vector<OtherFlowSummaryRow> StockReportService::other_flow_summary(
    const ReportFilter& filter) const {
  // 只统计已审核的其他出入库单据：被反审核的单据连同其回冲行一起排除。
  std::map<std::string, OtherFlowSummaryRow> grouped;
  db_.read([&](Conn& conn) {
    Stmt stmt(conn,
              "SELECT h.biz_category,"
              " SUM(CASE WHEN l.qty > 0 THEN l.qty ELSE 0 END),"
              " SUM(CASE WHEN l.qty > 0 THEN l.amount_cents ELSE 0 END),"
              " SUM(CASE WHEN l.qty < 0 THEN -l.qty ELSE 0 END),"
              " SUM(CASE WHEN l.qty < 0 THEN -l.amount_cents ELSE 0 END)"
              " FROM stock_ledger l"
              " JOIN doc_header h ON h.id = l.doc_id"
              " WHERE h.doc_type IN ('OTH_IN', 'OTH_OUT') AND h.status = 'APPROVED'"
              "   AND (? = '' OR substr(l.biz_time, 1, 10) >= ?)"
              "   AND (? = '' OR substr(l.biz_time, 1, 10) <= ?)"
              "   AND (? = 0 OR l.warehouse_id = ?)"
              "   AND (? = '' OR COALESCE(h.biz_category, '') = ?)"
              " GROUP BY h.biz_category;");
    stmt.bind(1, filter.from)
        .bind(2, filter.from)
        .bind(3, filter.to)
        .bind(4, filter.to)
        .bind(5, filter.warehouse_id)
        .bind(6, filter.warehouse_id)
        .bind(7, filter.biz_category)
        .bind(8, filter.biz_category);
    while (stmt.step()) {
      OtherFlowSummaryRow row;
      row.category = stmt.text(0);
      row.in_qty = stmt.i64(1);
      row.in_amount_cents = stmt.i64(2);
      row.out_qty = stmt.i64(3);
      row.out_amount_cents = stmt.i64(4);
      grouped[row.category] = std::move(row);
    }
  });
  // 固定顺序：赠品、期初、领用、报损、其他，保证页面与导出稳定。
  auto rank = [](const std::string& category) {
    if (category == "GIFT") return 0;
    if (category == "OPENING") return 1;
    if (category == "USAGE") return 2;
    if (category == "LOSS") return 3;
    if (category == "OTHER") return 4;
    return 5;
  };
  std::vector<OtherFlowSummaryRow> rows;
  rows.reserve(grouped.size());
  for (auto& [category, row] : grouped) {
    rows.push_back(std::move(row));
  }
  std::sort(rows.begin(), rows.end(), [&](const OtherFlowSummaryRow& left,
                                          const OtherFlowSummaryRow& right) {
    const int left_rank = rank(left.category);
    const int right_rank = rank(right.category);
    return left_rank != right_rank ? left_rank < right_rank : left.category < right.category;
  });
  return rows;
}

ReportTotals StockReportService::stock_ledger_totals(const ReportFilter& filter) const {
  ReportTotals totals;
  db_.read([&](Conn& conn) {
    Stmt stmt(conn,
              "SELECT COUNT(*), COALESCE(SUM(l.qty), 0), COALESCE(SUM(l.amount_cents), 0)"
              " FROM stock_ledger l"
              " JOIN doc_header h ON h.id = l.doc_id"
              " WHERE (? = '' OR substr(l.biz_time, 1, 10) >= ?)"
              "   AND (? = '' OR substr(l.biz_time, 1, 10) <= ?)"
              "   AND (? = 0 OR l.item_id = ?)"
              "   AND (? = 0 OR l.warehouse_id = ?)"
              "   AND (? = 0 OR l.qty * ? > 0)"
              "   AND (? = '' OR COALESCE(h.biz_category, '') = ?);");
    stmt.bind(1, filter.from)
        .bind(2, filter.from)
        .bind(3, filter.to)
        .bind(4, filter.to)
        .bind(5, filter.item_id)
        .bind(6, filter.item_id)
        .bind(7, filter.warehouse_id)
        .bind(8, filter.warehouse_id)
        .bind(9, static_cast<std::int64_t>(filter.qty_direction))
        .bind(10, static_cast<std::int64_t>(filter.qty_direction))
        .bind(11, filter.biz_category)
        .bind(12, filter.biz_category);
    if (stmt.step()) {
      totals.rows = stmt.i64(0);
      totals.qty = stmt.i64(1);
      totals.amount_cents = stmt.i64(2);
    }
  });
  return totals;
}

}  // namespace xiaotu
