// 销售域报表：销售毛利、销售汇总/明细（含流式导出）、明细合计与经营看板。

#include "report_internal.h"

#include "xiaotu/db.h"
#include "xiaotu/report_service.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace xiaotu {

std::vector<SalesProfitRow> ReportService::sales_profit(const ReportFilter& filter) const {
  std::vector<SalesProfitRow> rows;
  db_.read([&](Conn& conn) {
    Stmt stmt(conn,
              " SELECT i.id, i.code, i.name, i.unit,"
              " SUM(CASE WHEN h.doc_type = 'SAL_RET' THEN -l.qty ELSE l.qty END) AS qty,"
              " SUM(CASE WHEN h.doc_type = 'SAL_RET' THEN -l.amount_cents"
              "          ELSE l.amount_cents END) AS revenue_cents,"
              " -SUM(COALESCE(s.amount_cents, 0)) AS cost_cents"
              " FROM doc_header h"
              " JOIN doc_line l ON l.doc_id = h.id"
              " JOIN item i ON i.id = l.item_id"
              " LEFT JOIN stock_ledger s ON s.doc_id = h.id AND s.doc_line_id = l.id"
              "   AND s.biz_type = h.doc_type"
              " WHERE h.doc_type IN ('SAL_OUT', 'SAL_RET') AND h.status = 'APPROVED'"
              "   AND (? = '' OR h.doc_date >= ?)"
              "   AND (? = '' OR h.doc_date <= ?)"
              "   AND (? = 0 OR l.item_id = ?)"
              "   AND (? = 0 OR h.customer_id = ?)"
              " GROUP BY i.id"
              " ORDER BY i.code;");
    stmt.bind(1, filter.from)
        .bind(2, filter.from)
        .bind(3, filter.to)
        .bind(4, filter.to)
        .bind(5, filter.item_id)
        .bind(6, filter.item_id)
        .bind(7, filter.customer_id)
        .bind(8, filter.customer_id);
    while (stmt.step()) {
      SalesProfitRow row;
      row.item_id = stmt.i64(0);
      row.item_code = stmt.text(1);
      row.item_name = stmt.text(2);
      row.unit = stmt.text(3);
      row.qty = stmt.i64(4);
      row.revenue_cents = stmt.i64(5);
      row.cost_cents = stmt.i64(6);
      row.profit_cents = row.revenue_cents - row.cost_cents;
      rows.push_back(std::move(row));
    }
  });
  return rows;
}

std::vector<SalesSummaryRow> ReportService::sales_summary(const ReportFilter& filter,
                                                          std::string_view dimension) const {
  const bool by_salesperson = dimension == "salesperson";
  const std::string group_column = by_salesperson ? "h.salesperson_id" : "h.customer_id";
  const std::string name_expression =
      by_salesperson ? "COALESCE(NULLIF(MAX(h.salesperson_name), ''), '未指定业务员')"
                     : "COALESCE(NULLIF(MAX(h.customer), ''), '未指定客户')";  std::vector<SalesSummaryRow> rows;
  db_.read([&](Conn& conn) {
    Stmt stmt(conn,
              "SELECT " + group_column + ", " + name_expression +
                  ", COUNT(DISTINCT h.id), COUNT(DISTINCT h.customer_id),"
                  " SUM(CASE WHEN h.doc_type = 'SAL_OUT' THEN l.qty ELSE -l.qty END),"
                  " SUM(CASE WHEN h.doc_type = 'SAL_OUT' THEN l.amount_cents ELSE 0 END)"
                  "   AS sales_cents,"
                  " SUM(CASE WHEN h.doc_type = 'SAL_RET' THEN l.amount_cents ELSE 0 END)"
                  "   AS return_cents,"
                  " -SUM(COALESCE(s.amount_cents, 0))"
                  " FROM doc_header h"
                  " JOIN doc_line l ON l.doc_id = h.id"
                  " JOIN item i ON i.id = l.item_id"
                  " LEFT JOIN stock_ledger s ON s.doc_id = h.id AND s.doc_line_id = l.id"
                  "   AND s.biz_type = h.doc_type"
                  " WHERE h.doc_type IN ('SAL_OUT', 'SAL_RET') AND h.status = 'APPROVED'"
                  "   AND (? = '' OR h.doc_date >= ?)"
                  "   AND (? = '' OR h.doc_date <= ?)"
                  "   AND (? = 0 OR h.customer_id = ?)"
                  "   AND (? = 0 OR l.item_id = ?)"
                  "   AND (? = 0 OR h.warehouse_id = ?)"
                  "   AND (? = 0 OR h.salesperson_id = ?)"
                  " GROUP BY " + group_column +
                  " ORDER BY (sales_cents - return_cents) DESC, " + name_expression + " ASC;");
    // 未指定分组不隐藏，按净销售额排序后自然落位。
    stmt.bind(1, filter.from)
        .bind(2, filter.from)
        .bind(3, filter.to)
        .bind(4, filter.to)
        .bind(5, filter.customer_id)
        .bind(6, filter.customer_id)
        .bind(7, filter.item_id)
        .bind(8, filter.item_id)
        .bind(9, filter.warehouse_id)
        .bind(10, filter.warehouse_id)
        .bind(11, filter.salesperson_id)
        .bind(12, filter.salesperson_id);
    while (stmt.step()) {
      SalesSummaryRow row;
      row.group_id = stmt.i64(0);
      row.name = stmt.text(1);
      row.orders = stmt.i64(2);
      row.customers = stmt.i64(3);
      row.qty = stmt.i64(4);
      row.sales_cents = stmt.i64(5);
      row.return_cents = stmt.i64(6);
      row.net_cents = row.sales_cents - row.return_cents;
      row.cost_cents = stmt.i64(7);
      row.profit_cents = row.net_cents - row.cost_cents;
      rows.push_back(std::move(row));
    }
  });
  return rows;
}

bool ReportService::stream_sales_detail(
    const ReportFilter& filter,
    const std::function<bool(const SalesDetailRow&)>& sink) const {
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
    std::vector<SalesDetailRow> batch;
    db_.read([&](Conn& conn) {
      Stmt stmt(conn,
                "SELECT h.doc_date, h.doc_no,"
                " COALESCE(NULLIF(h.customer, ''), '未指定客户'),"
                " COALESCE(NULLIF(h.salesperson_name, ''), '未指定业务员'),"
                " i.code, i.name, i.spec, i.unit,"
                " CASE WHEN h.doc_type = 'SAL_RET' THEN -l.qty ELSE l.qty END,"
                " l.price_cents,"
                " CASE WHEN h.doc_type = 'SAL_RET' THEN -l.amount_cents ELSE l.amount_cents END,"
                " -COALESCE(s.amount_cents, 0), l.id"
                " FROM doc_header h"
                " JOIN doc_line l ON l.doc_id = h.id"
                " JOIN item i ON i.id = l.item_id"
                " LEFT JOIN stock_ledger s ON s.doc_id = h.id AND s.doc_line_id = l.id"
                "   AND s.biz_type = h.doc_type"
                " WHERE h.doc_type IN ('SAL_OUT', 'SAL_RET') AND h.status = 'APPROVED'"
                "   AND (? = '' OR h.doc_date >= ?)"
                "   AND (? = '' OR h.doc_date <= ?)"
                "   AND (? = 0 OR h.customer_id = ?)"
                "   AND (? = 0 OR l.item_id = ?)"
                "   AND (? = 0 OR h.warehouse_id = ?)"
                "   AND (? = 0 OR h.salesperson_id = ?)"
                "   AND (? = 0 OR h.doc_date > ?"
                "        OR (h.doc_date = ? AND (h.doc_no > ?"
                "            OR (h.doc_no = ? AND l.id > ?))))"
                " ORDER BY h.doc_date, h.doc_no, l.id"
                " LIMIT ? OFFSET ?;");
      stmt.bind(1, filter.from)
          .bind(2, filter.from)
          .bind(3, filter.to)
          .bind(4, filter.to)
          .bind(5, filter.customer_id)
          .bind(6, filter.customer_id)
          .bind(7, filter.item_id)
          .bind(8, filter.item_id)
          .bind(9, filter.warehouse_id)
          .bind(10, filter.warehouse_id)
          .bind(11, filter.salesperson_id)
          .bind(12, filter.salesperson_id)
          .bind(13, has_cursor ? std::int64_t{1} : std::int64_t{0})
          .bind(14, cursor_date)
          .bind(15, cursor_date)
          .bind(16, cursor_doc_no)
          .bind(17, cursor_doc_no)
          .bind(18, cursor_line_id)
          .bind(19, batch_limit)
          .bind(20, static_cast<std::int64_t>(offset));
      while (stmt.step()) {
        batch.push_back(report_internal::map_sales_row(stmt));
        cursor_line_id = stmt.i64(12);
      }
    });
    if (batch.empty()) {
      break;
    }
    for (const auto& row : batch) {
      if (!sink(row)) {
        return false;
      }
    }
    cursor_date = batch.back().date;
    cursor_doc_no = batch.back().doc_no;
    // cursor_line_id 已在读取批次时同步到最后一行。
    has_cursor = true;
    offset = 0;  // 偏移只作用于首批
    if (remaining > 0) {
      remaining -= static_cast<std::int64_t>(batch.size());
    }
    if (static_cast<std::int64_t>(batch.size()) < batch_limit) {
      break;
    }
  }
  return true;
}

std::vector<SalesDetailRow> ReportService::sales_detail(const ReportFilter& filter,
                                                        std::string_view dimension) const {
  (void)dimension;  // 两个维度的明细列相同，只是默认排序与汇总分组不同
  std::vector<SalesDetailRow> rows;
  stream_sales_detail(filter, [&rows](const SalesDetailRow& row) {
    rows.push_back(row);
    return true;
  });
  return rows;
}

SalesDetailTotals ReportService::sales_detail_totals(const ReportFilter& filter) const {
  SalesDetailTotals totals;
  db_.read([&](Conn& conn) {
    Stmt stmt(conn,
              "SELECT COUNT(*),"
              " SUM(CASE WHEN h.doc_type = 'SAL_RET' THEN -l.qty ELSE l.qty END),"
              " SUM(CASE WHEN h.doc_type = 'SAL_RET' THEN -l.amount_cents"
              "          ELSE l.amount_cents END),"
              " -SUM(COALESCE(s.amount_cents, 0))"
              " FROM doc_header h"
              " JOIN doc_line l ON l.doc_id = h.id"
              " LEFT JOIN stock_ledger s ON s.doc_id = h.id AND s.doc_line_id = l.id"
              "   AND s.biz_type = h.doc_type"
              " WHERE h.doc_type IN ('SAL_OUT', 'SAL_RET') AND h.status = 'APPROVED'"
              "   AND (? = '' OR h.doc_date >= ?)"
              "   AND (? = '' OR h.doc_date <= ?)"
              "   AND (? = 0 OR h.customer_id = ?)"
              "   AND (? = 0 OR l.item_id = ?)"
              "   AND (? = 0 OR h.warehouse_id = ?)"
              "   AND (? = 0 OR h.salesperson_id = ?);");
    stmt.bind(1, filter.from)
        .bind(2, filter.from)
        .bind(3, filter.to)
        .bind(4, filter.to)
        .bind(5, filter.customer_id)
        .bind(6, filter.customer_id)
        .bind(7, filter.item_id)
        .bind(8, filter.item_id)
        .bind(9, filter.warehouse_id)
        .bind(10, filter.warehouse_id)
        .bind(11, filter.salesperson_id)
        .bind(12, filter.salesperson_id);
    if (stmt.step()) {
      totals.rows = stmt.i64(0);
      totals.qty = stmt.i64(1);
      totals.amount_cents = stmt.i64(2);
      totals.cost_cents = stmt.i64(3);
      totals.profit_cents = totals.amount_cents - totals.cost_cents;
    }
  });
  return totals;
}

DashboardResult ReportService::dashboard(std::string_view today) const {  DashboardResult result;
  result.today = std::string(today);
  result.month_start = result.today.size() >= 7 ? result.today.substr(0, 7) + "-01" : "";
  db_.read([&](Conn& conn) {
    const auto sales_range = [&](const std::string& from, const std::string& to,
                                 std::int64_t* sales, std::int64_t* returns,
                                 std::int64_t* cost) {
      Stmt stmt(conn,
                "SELECT"
                " SUM(CASE WHEN h.doc_type = 'SAL_OUT' THEN l.amount_cents ELSE 0 END),"
                " SUM(CASE WHEN h.doc_type = 'SAL_RET' THEN l.amount_cents ELSE 0 END),"
                " -SUM(COALESCE(s.amount_cents, 0))"
                " FROM doc_header h"
                " JOIN doc_line l ON l.doc_id = h.id"
                " LEFT JOIN stock_ledger s ON s.doc_id = h.id AND s.doc_line_id = l.id"
                "   AND s.biz_type = h.doc_type"
                " WHERE h.doc_type IN ('SAL_OUT', 'SAL_RET') AND h.status = 'APPROVED'"
                "   AND h.doc_date >= ? AND h.doc_date <= ?;");
      stmt.bind(1, from).bind(2, to);
      if (stmt.step()) {
        *sales = stmt.i64(0);
        *returns = stmt.i64(1);
        *cost = stmt.i64(2);
      }
    };
    sales_range(result.today, result.today, &result.today_sales_cents,
                &result.today_return_cents, &result.today_cost_cents);
    sales_range(result.month_start, result.today, &result.month_sales_cents,
                &result.month_return_cents, &result.month_cost_cents);
    result.today_profit_cents =
        result.today_sales_cents - result.today_return_cents - result.today_cost_cents;
    result.month_profit_cents =
        result.month_sales_cents - result.month_return_cents - result.month_cost_cents;
    {
      Stmt stmt(conn, "SELECT COALESCE(SUM(amount_cents), 0) FROM stock_balance;");
      if (stmt.step()) result.stock_value_cents = stmt.i64(0);
    }
    {
      Stmt stmt(conn,
                // 欠款按 partner 维度归集：历史 C:/S: 与合并前的 P: 都随 merged_into 并到保留档案。
                "WITH RECURSIVE merge_chain(src_id, root_id) AS ("
                "  SELECT id, id FROM partner WHERE merged_into = 0"
                "  UNION ALL SELECT p.id, m.root_id FROM partner p"
                "    JOIN merge_chain m ON p.merged_into = m.src_id),"
                " key_dim(key, dim) AS ("
                "  SELECT 'P:' || src_id, 'P:' || root_id FROM merge_chain"
                "  UNION ALL SELECT 'C:' || c.id, 'P:' || COALESCE(mc.root_id, c.id)"
                "    FROM customer c LEFT JOIN merge_chain mc ON mc.src_id = c.id"
                "  UNION ALL SELECT 'S:' || m.legacy_id, 'P:' || COALESCE(mc.root_id, m.partner_id)"
                "    FROM partner_legacy_map m LEFT JOIN merge_chain mc ON mc.src_id = m.partner_id)"
                " SELECT CASE WHEN COALESCE(d.dim, e.partner_key) LIKE 'P:%'"
                "         THEN CAST(substr(COALESCE(d.dim, e.partner_key), 3) AS INTEGER)"
                "         ELSE 0 END AS partner_id,"
                " COALESCE(NULLIF(MAX(p.name), ''), MAX(e.partner_name), '未指定客户'),"
                " SUM(e.amount_cents - e.settled_cents)"
                " FROM ar_ap_entry e"
                " LEFT JOIN key_dim d ON d.key = e.partner_key"
                " LEFT JOIN partner p ON p.id = CASE"
                "   WHEN COALESCE(d.dim, e.partner_key) LIKE 'P:%'"
                "   THEN CAST(substr(COALESCE(d.dim, e.partner_key), 3) AS INTEGER) ELSE 0 END"
                " WHERE e.direction = 1 AND e.status IN ('OPEN', 'PARTIAL')"
                " GROUP BY COALESCE(d.dim, e.partner_key)"
                " ORDER BY SUM(e.amount_cents - e.settled_cents) DESC"
                " LIMIT 10;");
      while (stmt.step()) {
        DashboardDebtor debtor;
        debtor.partner_id = stmt.i64(0);
        debtor.name = stmt.text(1);
        debtor.outstanding_cents = stmt.i64(2);
        result.top_debtors.push_back(std::move(debtor));
      }
    }
  });
  return result;
}

}  // namespace xiaotu
