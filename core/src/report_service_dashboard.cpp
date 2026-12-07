#include "report_internal.h"

#include "xiaotu/db.h"
#include "xiaotu/report_service.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace xiaotu {

DashboardResult DashboardService::dashboard(std::string_view today) const {
  DashboardResult result;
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
