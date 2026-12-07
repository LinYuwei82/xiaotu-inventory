// 往来域报表：账龄分析与企业往来对账单。

#include "report_internal.h"

#include "xiaotu/db.h"
#include "xiaotu/partner_resolve.h"
#include "xiaotu/report_service.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace xiaotu {
namespace {

// 往来档案名称：优先按 partner_key 前缀查档案，查不到再回落到台账上的名称快照。
std::string archive_name(Conn& conn, const std::string& partner_key) {
  return partner_key_name(conn, partner_key);
}

std::string ledger_name(Conn& conn, const std::string& partner_key) {
  Stmt entry(conn,
             "SELECT partner_name FROM ar_ap_entry WHERE partner_key = ?"
             " ORDER BY id DESC LIMIT 1;");
  entry.bind(1, partner_key);
  if (entry.step()) return entry.text(0);
  Stmt settlement(conn,
                  "SELECT partner_name FROM settlement WHERE partner_key = ?"
                  " ORDER BY id DESC LIMIT 1;");
  settlement.bind(1, partner_key);
  if (settlement.step()) return settlement.text(0);
  return {};
}

struct StatementRaw {
  std::string date;
  std::int64_t id = 0;
  int rank = 0;  // 同一天先列单据，再列核销
  StatementLine line;
};

int bind_aliases(Stmt& stmt, int index, const std::vector<std::string>& aliases) {
  for (const auto& alias : aliases) stmt.bind(index++, alias);
  return index;
}

std::int64_t statement_opening(Conn& conn, const std::vector<std::string>& aliases,
                               const std::string& marks, int direction,
                               const std::string& from) {
  // 期初：期间开始前的单据金额减去已核销金额（含撤销产生的负数记录）。
  Stmt stmt(conn,
            "SELECT COALESCE((SELECT SUM(amount_cents) FROM ar_ap_entry"
            "                 WHERE partner_key IN (" + marks + ") AND direction = ?"
            "                   AND status <> 'VOIDED' AND biz_date < ?), 0)"
            "     - COALESCE((SELECT SUM(amount_cents) FROM settlement"
            "                 WHERE partner_key IN (" + marks + ") AND direction = ?"
            "                   AND settled_on < ?), 0);");
  int index = bind_aliases(stmt, 1, aliases);
  stmt.bind(index++, static_cast<std::int64_t>(direction)).bind(index++, from);
  index = bind_aliases(stmt, index, aliases);
  stmt.bind(index++, static_cast<std::int64_t>(direction)).bind(index, from);
  return stmt.step() ? stmt.i64(0) : 0;
}

void append_document_lines(Conn& conn, const std::vector<std::string>& aliases,
                           const std::string& marks, int direction, const std::string& from,
                           const std::string& to, std::vector<StatementRaw>& raw) {
  Stmt stmt(conn,
            "SELECT id, biz_date, doc_no, doc_type, amount_cents FROM ar_ap_entry"
            " WHERE partner_key IN (" + marks + ") AND direction = ?"
            "   AND status <> 'VOIDED'"
            "   AND (? = '' OR biz_date >= ?)"
            "   AND (? = '' OR biz_date <= ?)"
            " ORDER BY biz_date, id;");
  int index = bind_aliases(stmt, 1, aliases);
  stmt.bind(index++, static_cast<std::int64_t>(direction))
      .bind(index++, from)
      .bind(index++, from)
      .bind(index++, to)
      .bind(index, to);
  while (stmt.step()) {
    StatementRaw row;
    row.id = stmt.i64(0);
    row.date = stmt.text(1);
    row.rank = 0;
    row.line.date = row.date;
    row.line.kind = "DOC";
    row.line.doc_no = stmt.text(2);
    row.line.doc_type = stmt.text(3);
    const std::int64_t delta = stmt.i64(4);
    if (delta >= 0) row.line.increase_cents = delta;
    else row.line.decrease_cents = -delta;
    raw.push_back(std::move(row));
  }
}

void append_settlement_lines(Conn& conn, const std::vector<std::string>& aliases,
                             const std::string& marks, int direction, const std::string& from,
                             const std::string& to, std::vector<StatementRaw>& raw) {
  Stmt stmt(conn,
            "SELECT s.id, s.settled_on, s.settle_no, s.amount_cents, s.reverses_id, s.note,"
            "       COALESCE(o.settle_no, '')"
            " FROM settlement s"
            " LEFT JOIN settlement o ON o.id = s.reverses_id"
            " WHERE s.partner_key IN (" + marks + ") AND s.direction = ?"
            "   AND (? = '' OR s.settled_on >= ?)"
            "   AND (? = '' OR s.settled_on <= ?)"
            " ORDER BY s.settled_on, s.id;");
  int index = bind_aliases(stmt, 1, aliases);
  stmt.bind(index++, static_cast<std::int64_t>(direction))
      .bind(index++, from)
      .bind(index++, from)
      .bind(index++, to)
      .bind(index, to);
  while (stmt.step()) {
    StatementRaw row;
    row.id = stmt.i64(0);
    row.date = stmt.text(1);
    row.rank = 1;
    row.line.date = row.date;
    row.line.kind = "SETTLE";
    row.line.doc_no = stmt.text(2);
    row.line.note = stmt.text(5);
    row.line.is_reverse = stmt.i64(4) != 0;
    row.line.reverses_no = stmt.text(6);
    const std::int64_t delta = -stmt.i64(3);
    if (delta >= 0) row.line.increase_cents = delta;
    else row.line.decrease_cents = -delta;
    raw.push_back(std::move(row));
  }
}

void apply_statement_lines(StatementResult& result, std::vector<StatementRaw>& raw) {
  std::stable_sort(raw.begin(), raw.end(), [](const StatementRaw& a, const StatementRaw& b) {
    if (a.date != b.date) return a.date < b.date;
    if (a.rank != b.rank) return a.rank < b.rank;
    return a.id < b.id;
  });

  std::int64_t balance = result.opening_cents;
  for (auto& row : raw) {
    balance += row.line.increase_cents - row.line.decrease_cents;
    row.line.balance_cents = balance;
    result.increase_cents += row.line.increase_cents;
    result.decrease_cents += row.line.decrease_cents;
    if (row.line.kind == "SETTLE") {
      // 净额按「减少 − 增加」口径：正常收付款为正，撤销冲回为负。
      result.settle_net_cents += row.line.decrease_cents - row.line.increase_cents;
      if (row.line.is_reverse) {
        ++result.reverse_count;
        result.reverse_cents += row.line.increase_cents;
      }
    }
    result.lines.push_back(std::move(row.line));
  }
  result.closing_cents = balance;
}

}  // namespace

std::vector<AgingRow> FinanceReportService::ar_ap_aging(int direction, std::string_view as_of) const {
  std::vector<AgingRow> rows;
  db_.read([&](Conn& conn) {
    Stmt stmt(conn,
              // 归集前把历史 C:/S: 键折成 partner 维度，与新 P: 键合并成一行；
              // 合并过的档案沿 merged_into 链折算到保留档案；T: 与查不到归属的键保持自身。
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
              " SELECT COALESCE(d.dim, t.partner_key) AS dim_key,"
              " COALESCE(NULLIF(p.name, ''), MAX(t.partner_name)) AS partner_name,"
              " t.direction,"
              " SUM(t.outstanding_cents) AS total_cents,"
              " SUM(CASE WHEN t.due_date = '' OR t.due_date >= ?1 THEN t.outstanding_cents ELSE 0 END)"
              "   AS not_due_cents,"
              " SUM(CASE WHEN t.due_date <> '' AND t.due_date < ?1"
              "          AND CAST(julianday(?1) - julianday(t.due_date) AS INTEGER) BETWEEN 1 AND 30"
              "          THEN t.outstanding_cents ELSE 0 END) AS d1_30_cents,"
              " SUM(CASE WHEN t.due_date <> '' AND t.due_date < ?1"
              "          AND CAST(julianday(?1) - julianday(t.due_date) AS INTEGER) BETWEEN 31 AND 60"
              "          THEN t.outstanding_cents ELSE 0 END) AS d31_60_cents,"
              " SUM(CASE WHEN t.due_date <> '' AND t.due_date < ?1"
              "          AND CAST(julianday(?1) - julianday(t.due_date) AS INTEGER) BETWEEN 61 AND 90"
              "          THEN t.outstanding_cents ELSE 0 END) AS d61_90_cents,"
              " SUM(CASE WHEN t.due_date <> '' AND t.due_date < ?1"
              "          AND CAST(julianday(?1) - julianday(t.due_date) AS INTEGER) > 90"
              "          THEN t.outstanding_cents ELSE 0 END) AS d90_plus_cents"
              " FROM (SELECT e.partner_key, e.partner_name, e.direction, e.due_date,"
              "         e.amount_cents - COALESCE(("
              "           SELECT SUM(a.amount_cents) FROM settlement_allocation a"
              "           JOIN settlement s ON s.id = a.settlement_id"
              "           WHERE a.entry_id = e.id AND s.settled_on <= ?1), 0)"
              "           AS outstanding_cents"
              "       FROM ar_ap_entry e"
              // 时点快照：业务日期晚于截止日的不计入。
              "       WHERE e.status <> 'VOIDED' AND e.biz_date <= ?1"
              "         AND (?2 = 0 OR e.direction = ?2)) t"
              " LEFT JOIN key_dim d ON d.key = t.partner_key"
              " LEFT JOIN partner p ON p.id = CASE"
              "   WHEN COALESCE(d.dim, t.partner_key) LIKE 'P:%'"
              "   THEN CAST(substr(COALESCE(d.dim, t.partner_key), 3) AS INTEGER) ELSE 0 END"
              " WHERE t.outstanding_cents <> 0"
              " GROUP BY COALESCE(d.dim, t.partner_key), t.direction"
              " ORDER BY total_cents DESC;");
    stmt.bind(1, std::string(as_of)).bind(2, static_cast<std::int64_t>(direction));
    while (stmt.step()) {
      AgingRow row;
      row.partner_key = stmt.text(0);
      row.partner_name = stmt.text(1);
      row.direction = static_cast<int>(stmt.i64(2));
      row.total_cents = stmt.i64(3);
      row.not_due_cents = stmt.i64(4);
      row.d1_30_cents = stmt.i64(5);
      row.d31_60_cents = stmt.i64(6);
      row.d61_90_cents = stmt.i64(7);
      row.d90_plus_cents = stmt.i64(8);
      rows.push_back(std::move(row));
    }
  });
  return rows;
}

StatementResult FinanceReportService::partner_statement(std::string_view partner_key, int direction,
                                                 std::string_view from,
                                                 std::string_view to) const {
  StatementResult result;
  result.partner_key = std::string(partner_key);
  result.direction = direction == -1 ? -1 : 1;
  result.from = std::string(from);
  result.to = std::string(to);

  const std::string from_text = result.from;
  const std::string to_text = result.to;
  db_.read([&](Conn& conn) {
    result.partner_name = archive_name(conn, result.partner_key);
    if (result.partner_name.empty()) {
      result.partner_name = ledger_name(conn, result.partner_key);
    }
    // 同一单位的历史 C:/S: 单与新 P: 单合并对账：按 partner 维度取全部别名键。
    const std::vector<std::string> aliases = partner_key_aliases(conn, result.partner_key);
    const std::string marks = report_internal::mark_list(aliases.size());

    result.opening_cents =
        statement_opening(conn, aliases, marks, result.direction, from_text);
    std::vector<StatementRaw> raw;
    append_document_lines(conn, aliases, marks, result.direction, from_text, to_text, raw);
    append_settlement_lines(conn, aliases, marks, result.direction, from_text, to_text, raw);
    apply_statement_lines(result, raw);
  });
  return result;
}

}  // namespace xiaotu
