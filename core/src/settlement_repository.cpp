#include "settlement_internal.h"

#include <exception>
#include <string>
#include <utility>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/ids.h"

namespace xiaotu {
namespace {

std::string mark_list(std::size_t count) {
  std::string marks;
  for (std::size_t i = 0; i < count; ++i) {
    if (i != 0) marks += ", ";
    marks += "?";
  }
  return marks;
}

constexpr const char* kSettlementColumns =
    "id, settle_no, direction, partner_key, partner_name, amount_cents,"
    " settled_on, reverses_id, note, account_id, method, operator";

SettlementRow read_settlement(const Stmt& stmt) {
  return SettlementRow{.id = stmt.i64(0),
                       .settle_no = stmt.text(1),
                       .direction = static_cast<int>(stmt.i64(2)),
                       .partner_key = stmt.text(3),
                       .partner_name = stmt.text(4),
                       .amount_cents = stmt.i64(5),
                       .settled_on = stmt.text(6),
                       .reverses_id = stmt.i64(7),
                       .note = stmt.text(8),
                       .account_id = stmt.i64(9),
                       .method = stmt.text(10),
                       .operator_name = stmt.text(11)};
}

}  // namespace

bool SettlementRepository::account_active(Conn& conn, std::int64_t account_id) {
  Stmt stmt(conn,
            "SELECT 1 FROM fund_account WHERE id = ? AND is_deleted = 0 AND status = 1;");
  stmt.bind(1, account_id);
  return stmt.step();
}

std::optional<std::int64_t> SettlementRepository::account_opening(Conn& conn,
                                                                  std::int64_t account_id) {
  Stmt stmt(conn, "SELECT opening_cents FROM fund_account WHERE id = ?;");
  stmt.bind(1, account_id);
  if (!stmt.step()) return std::nullopt;
  return stmt.i64(0);
}

std::int64_t SettlementRepository::all_accounts_opening(Conn& conn) {
  Stmt stmt(conn,
            "SELECT COALESCE(SUM(opening_cents), 0) FROM fund_account WHERE is_deleted = 0;");
  return stmt.step() ? stmt.i64(0) : 0;
}

std::string SettlementRepository::partner_name(Conn& conn, std::string_view partner_key) {
  const auto query = [&](const char* sql, const std::string& id_text) {
    Stmt stmt(conn, sql);
    stmt.bind(1, std::stoll(id_text));
    return stmt.step() ? stmt.text(0) : std::string{};
  };
  try {
    // C:<id> 客户、S:<id> 供应商、P:<id> 合表档案；T: 文本键没有档案。
    if (partner_key.rfind("C:", 0) == 0) {
      return query("SELECT name FROM customer WHERE id = ? AND is_deleted = 0;",
                   std::string(partner_key.substr(2)));
    }
    if (partner_key.rfind("S:", 0) == 0) {
      return query("SELECT name FROM supplier WHERE id = ? AND is_deleted = 0;",
                   std::string(partner_key.substr(2)));
    }
    if (partner_key.rfind("P:", 0) == 0) {
      return query("SELECT name FROM partner WHERE id = ? AND is_deleted = 0;",
                   std::string(partner_key.substr(2)));
    }
  } catch (const std::exception&) {
    return {};
  }
  return {};
}

std::optional<ArApEntryState> SettlementRepository::load_entry(Conn& conn,
                                                               std::int64_t entry_id) {
  Stmt stmt(conn,
            "SELECT id, amount_cents, settled_cents, partner_key, partner_name, direction, status"
            " FROM ar_ap_entry WHERE id = ?;");
  stmt.bind(1, entry_id);
  if (!stmt.step()) return std::nullopt;
  ArApEntryState state;
  state.id = stmt.i64(0);
  state.amount = stmt.i64(1);
  state.settled = stmt.i64(2);
  state.partner_key = stmt.text(3);
  state.partner_name = stmt.text(4);
  state.direction = static_cast<int>(stmt.i64(5));
  state.status = stmt.text(6);
  return state;
}

void SettlementRepository::apply_allocation(Conn& conn, std::int64_t entry_id,
                                            std::int64_t amount) {
  Stmt update(conn, "UPDATE ar_ap_entry SET settled_cents = settled_cents + ? WHERE id = ?;");
  update.bind(1, amount).bind(2, entry_id).run();
  // 状态由缓存金额派生：0 未核销，全额已核销，其余为部分核销。
  Stmt status(conn,
              "UPDATE ar_ap_entry SET status = CASE"
              " WHEN settled_cents = 0 THEN 'OPEN'"
              " WHEN settled_cents = amount_cents THEN 'SETTLED'"
              " ELSE 'PARTIAL' END"
              " WHERE id = ? AND status <> 'VOIDED';");
  status.bind(1, entry_id).run();
}

std::string SettlementRepository::last_settle_no(Conn& conn, std::string_view prefix) {
  Stmt stmt(conn,
            "SELECT settle_no FROM settlement WHERE settle_no LIKE ?"
            " ORDER BY settle_no DESC LIMIT 1;");
  stmt.bind(1, std::string(prefix) + "%");
  return stmt.step() ? stmt.text(0) : std::string{};
}

void SettlementRepository::insert(Conn& conn, const SettlementRow& row,
                                  std::string_view created_at, std::string_view created_by) {
  Stmt header(conn,
              "INSERT INTO settlement (id, settle_no, direction, partner_key, partner_name,"
              " amount_cents, settled_on, reverses_id, note, created_at, created_by,"
              " account_id, method, operator)"
              " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
  header.bind(1, row.id)
      .bind(2, row.settle_no)
      .bind(3, static_cast<std::int64_t>(row.direction))
      .bind(4, row.partner_key)
      .bind(5, row.partner_name)
      .bind(6, row.amount_cents)
      .bind(7, row.settled_on)
      .bind(8, row.reverses_id)
      .bind(9, row.note)
      .bind(10, std::string(created_at))
      .bind(11, std::string(created_by))
      .bind(12, row.account_id)
      .bind(13, row.method)
      .bind(14, row.operator_name)
      .run();
}

std::optional<SettlementRow> SettlementRepository::load(Conn& conn,
                                                         std::int64_t settlement_id) {
  Stmt stmt(conn, std::string("SELECT ") + kSettlementColumns +
                      " FROM settlement WHERE id = ?;");
  stmt.bind(1, settlement_id);
  if (!stmt.step()) return std::nullopt;
  return read_settlement(stmt);
}

bool SettlementRepository::has_reversal(Conn& conn, std::int64_t settlement_id) {
  Stmt check(conn, "SELECT 1 FROM settlement WHERE reverses_id = ? LIMIT 1;");
  check.bind(1, settlement_id);
  return check.step();
}

void SettlementRepository::insert_allocation(Conn& conn, std::int64_t settlement_id,
                                             std::int64_t entry_id, std::int64_t amount,
                                             std::string_view created_at) {
  Stmt allocation(conn,
                  "INSERT INTO settlement_allocation (id, settlement_id, entry_id,"
                  " amount_cents, created_at) VALUES (?, ?, ?, ?, ?);");
  allocation.bind(1, next_id())
      .bind(2, settlement_id)
      .bind(3, entry_id)
      .bind(4, amount)
      .bind(5, std::string(created_at))
      .run();
}

std::vector<AllocationInput> SettlementRepository::allocations_of(
    Conn& conn, std::int64_t settlement_id) {
  std::vector<AllocationInput> allocations;
  Stmt stmt(conn,
            "SELECT entry_id, amount_cents FROM settlement_allocation"
            " WHERE settlement_id = ?;");
  stmt.bind(1, settlement_id);
  while (stmt.step()) {
    allocations.push_back(AllocationInput{stmt.i64(0), -stmt.i64(1)});
  }
  return allocations;
}

std::vector<SettlementRow> SettlementRepository::list(
    Conn& conn, int direction, const std::vector<std::string>& partner_keys) {
  std::vector<SettlementRow> rows;
  std::string sql = std::string("SELECT ") + kSettlementColumns +
                    " FROM settlement WHERE (? = 0 OR direction = ?)";
  if (!partner_keys.empty()) {
    sql += " AND partner_key IN (" + mark_list(partner_keys.size()) + ")";
  }
  sql += " ORDER BY settled_on DESC, id DESC;";
  Stmt stmt(conn, sql);
  int index = 1;
  stmt.bind(index++, static_cast<std::int64_t>(direction))
      .bind(index++, static_cast<std::int64_t>(direction));
  for (const auto& key : partner_keys) stmt.bind(index++, key);
  while (stmt.step()) rows.push_back(read_settlement(stmt));
  return rows;
}

std::int64_t SettlementRepository::prior_sum(Conn& conn, std::int64_t account_id,
                                             std::string_view start) {
  Stmt prior(conn,
             "SELECT COALESCE(SUM(CASE WHEN direction = 1 THEN amount_cents"
             "                         ELSE -amount_cents END), 0)"
             " FROM settlement WHERE (? = -1 OR account_id = ?) AND settled_on < ?;");
  prior.bind(1, account_id).bind(2, account_id).bind(3, std::string(start));
  return prior.step() ? prior.i64(0) : 0;
}

std::vector<LedgerEntry> SettlementRepository::ledger_rows(Conn& conn,
                                                           std::int64_t account_id,
                                                           std::string_view start,
                                                           std::string_view end) {
  std::vector<LedgerEntry> rows;
  Stmt stmt(conn,
            "SELECT settled_on, settle_no, partner_name, method, operator, note, direction,"
            " amount_cents FROM settlement"
            " WHERE (? = -1 OR account_id = ?)"
            "   AND settled_on >= ? AND settled_on <= ?"
            " ORDER BY settled_on, id;");
  stmt.bind(1, account_id)
      .bind(2, account_id)
      .bind(3, std::string(start))
      .bind(4, std::string(end));
  while (stmt.step()) {
    LedgerEntry entry;
    FundLedgerRow& row = entry.row;
    row.settled_on = stmt.text(0);
    row.settle_no = stmt.text(1);
    row.partner_name = stmt.text(2);
    row.method = stmt.text(3);
    row.operator_name = stmt.text(4);
    row.note = stmt.text(5);
    row.direction = static_cast<int>(stmt.i64(6));
    const std::int64_t amount = stmt.i64(7);
    // 列名已表达方向，金额只展示绝对值；撤销行（金额为负）由备注与类型说明。
    // 余额累计用带方向符号：收款为正、付款为负。
    entry.signed_amount = row.direction == 1 ? amount : -amount;
    if (row.direction == 1) {
      row.income_cents = amount < 0 ? -amount : amount;
    } else {
      row.expense_cents = amount < 0 ? -amount : amount;
    }
    rows.push_back(std::move(entry));
  }
  return rows;
}

std::vector<FundBalanceRow> SettlementRepository::account_balances(Conn& conn,
                                                                   std::string_view cut) {
  std::vector<FundBalanceRow> rows;
  Stmt stmt(conn,
            "SELECT a.id, a.code, a.name, a.kind, a.opening_cents,"
            " COALESCE(SUM(CASE WHEN s.direction = 1 THEN s.amount_cents ELSE 0 END), 0),"
            " COALESCE(SUM(CASE WHEN s.direction = -1 THEN s.amount_cents ELSE 0 END), 0)"
            " FROM fund_account a"
            " LEFT JOIN settlement s ON s.account_id = a.id AND s.settled_on <= ?"
            " WHERE a.is_deleted = 0"
            " GROUP BY a.id ORDER BY a.sort_order, a.id;");
  stmt.bind(1, std::string(cut));
  while (stmt.step()) {
    FundBalanceRow row;
    row.id = stmt.i64(0);
    row.code = stmt.text(1);
    row.name = stmt.text(2);
    row.kind = stmt.text(3);
    row.opening_cents = stmt.i64(4);
    row.inflow_cents = stmt.i64(5);
    row.outflow_cents = stmt.i64(6);
    row.balance_cents = row.opening_cents + row.inflow_cents - row.outflow_cents;
    rows.push_back(row);
  }

  // 历史记录没有账户归属，单独列一组，避免金额凭空消失。
  Stmt legacy(conn,
              "SELECT COUNT(*),"
              " COALESCE(SUM(CASE WHEN direction = 1 THEN amount_cents ELSE 0 END), 0),"
              " COALESCE(SUM(CASE WHEN direction = -1 THEN amount_cents ELSE 0 END), 0)"
              " FROM settlement WHERE account_id = 0 AND settled_on <= ?;");
  legacy.bind(1, std::string(cut));
  if (legacy.step() && legacy.i64(0) > 0) {
    FundBalanceRow row;
    row.id = 0;
    row.name = "未指定账户";
    row.kind = "OTHER";
    row.inflow_cents = legacy.i64(1);
    row.outflow_cents = legacy.i64(2);
    row.balance_cents = row.inflow_cents - row.outflow_cents;
    rows.push_back(row);
  }
  return rows;
}

}  // namespace xiaotu
