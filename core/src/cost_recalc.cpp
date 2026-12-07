#include "xiaotu/cost_recalc.h"

#include "xiaotu/db.h"

#include <map>
#include <string>
#include <string_view>
#include <utility>

#include "xiaotu/document.h"
#include "xiaotu/qty.h"

namespace xiaotu {
namespace {

struct BalanceState {
  std::int64_t qty = 0;
  std::int64_t amount = 0;
};

struct BookBalance {
  std::int64_t qty = 0;
  std::int64_t amount = 0;
  bool exists = false;
};

struct LineAmounts {
  std::int64_t regular = 0;  // 正方向（调拨为出库腿）的重算金额
  std::int64_t in_leg = 0;   // 调拨入库腿的重算金额
  bool has_regular = false;
  bool has_in_leg = false;
};

bool ends_with(std::string_view text, std::string_view suffix) {
  return text.size() >= suffix.size() &&
         text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string where_clause(std::int64_t item_id, std::int64_t warehouse_id,
                         const char* alias) {
  std::string sql;
  if (item_id > 0) {
    sql += " AND " + std::string(alias) + "item_id = " + std::to_string(item_id);
  }
  if (warehouse_id > 0) {
    sql += " AND " + std::string(alias) + "warehouse_id = " + std::to_string(warehouse_id);
  }
  return sql;
}

using BalanceKey = std::pair<std::int64_t, std::int64_t>;
using ReplayMap = std::map<BalanceKey, BalanceState>;
using BookMap = std::map<BalanceKey, BookBalance>;
using LineAmountMap = std::map<std::int64_t, LineAmounts>;
using ItemNameMap = std::map<std::int64_t, std::pair<std::string, std::string>>;

void load_meta(Conn& conn, bool& cost_basis_net, ItemNameMap& item_names,
               std::map<std::int64_t, std::string>& warehouse_names) {
  {
    Stmt stmt(conn, "SELECT value FROM app_setting WHERE key = 'cost_basis';");
    if (stmt.step()) {
      cost_basis_net = stmt.text(0) == "NET";
    }
  }
  {
    Stmt stmt(conn, "SELECT id, code, name FROM item;");
    while (stmt.step()) {
      item_names[stmt.i64(0)] = {stmt.text(1), stmt.text(2)};
    }
  }
  {
    Stmt stmt(conn, "SELECT id, name FROM warehouse;");
    while (stmt.step()) {
      warehouse_names[stmt.i64(0)] = stmt.text(1);
    }
  }
}

void load_book(Conn& conn, std::int64_t item_id, std::int64_t warehouse_id, BookMap& book) {
  const std::string sql =
      "SELECT warehouse_id, item_id, qty, amount_cents FROM stock_balance WHERE 1 = 1" +
      where_clause(item_id, warehouse_id, " ") + ";";
  Stmt stmt(conn, sql);
  while (stmt.step()) {
    const auto key = std::make_pair(stmt.i64(0), stmt.i64(1));
    book[key] = BookBalance{stmt.i64(2), stmt.i64(3), true};
  }
}

std::int64_t positive_amount(const std::string& biz_type, std::int64_t qty,
                             std::int64_t price, std::int64_t net_cents,
                             bool cost_basis_net, const BalanceState& state,
                             LineAmounts& line, std::int64_t stored_amount) {
  if (biz_type == "STK_CNT_IN") {
    // 盘盈：按当时结存的移动加权平均计价，不能走调拨入库腿分支。
    line.regular = state.qty > 0 ? moving_average_cost(qty, price, state.qty, state.amount)
                                 : mul_qty_price(qty, price);
    line.has_regular = true;
    return line.regular;
  }
  if (biz_type == "PUR_IN") {
    // 与 document.cpp 的 cost_hook 一致：NET 口径按行净额入账。
    line.regular = cost_basis_net ? net_cents : mul_qty_price(qty, price);
    line.has_regular = true;
    return line.regular;
  }
  if (biz_type == "SAL_RET") {
    // 销售退货按退货时的移动加权成本入库，与 document.cpp 的成本钩子一致；
    // 单据上的销售单价只影响应收红字，不参与库存金额。
    line.regular = state.qty > 0 ? moving_average_cost(qty, price, state.qty, state.amount) : 0;
    line.has_regular = true;
    return line.regular;
  }
  if (ends_with(biz_type, "_IN")) {
    // 调拨入库腿：金额与出库腿一致。
    line.in_leg = line.has_regular ? -line.regular : stored_amount;
    line.has_in_leg = true;
    return line.in_leg;
  }
  return stored_amount;
}

std::int64_t negative_amount(const std::string& biz_type, std::int64_t qty,
                             std::int64_t price, std::int64_t net_cents,
                             bool cost_basis_net, const BalanceState& state,
                             LineAmounts& line, std::int64_t stored_amount) {
  if (biz_type == "STK_CNT_IN_REVERSE") {
    // 盘盈回冲：金额取盘盈行的负值，而不是误判成调拨入库腿回冲。
    return line.has_regular ? -line.regular : stored_amount;
  }
  if (ends_with(biz_type, "_IN_REVERSE")) {
    return line.has_in_leg ? -line.in_leg : stored_amount;
  }
  if (ends_with(biz_type, "REVERSE")) {
    return line.has_regular ? -line.regular : stored_amount;
  }
  if (biz_type == "PUR_RET") {
    // 采购退货同样走 amount_by_unit_price：NET 口径取净额的反向金额。
    line.regular = cost_basis_net ? -net_cents : mul_qty_price(qty, price);
    line.has_regular = true;
    return line.regular;
  }
  line.regular = -moving_average_cost(-qty, price, state.qty, state.amount);
  line.has_regular = true;
  return line.regular;
}

void replay_ledger(Conn& conn, std::int64_t item_id, std::int64_t warehouse_id,
                   bool cost_basis_net, ReplayMap& replay, LineAmountMap& line_amounts,
                   CostRecalcResult& result) {
  const std::string sql =
      "SELECT l.warehouse_id, l.item_id, l.qty, l.amount_cents, l.biz_type,"
      " l.doc_line_id, COALESCE(d.price_cents, 0), COALESCE(d.net_cents, 0)"
      " FROM stock_ledger l LEFT JOIN doc_line d ON d.id = l.doc_line_id"
      " WHERE 1 = 1" +
      where_clause(item_id, warehouse_id, "l.") + " ORDER BY l.id;";
  Stmt stmt(conn, sql);
  while (stmt.step()) {
    ++result.ledger_rows;
    const std::int64_t wh = stmt.i64(0);
    const std::int64_t item = stmt.i64(1);
    const std::int64_t qty = stmt.i64(2);
    const std::int64_t stored_amount = stmt.i64(3);
    const std::string biz_type = stmt.text(4);
    const std::int64_t line_id = stmt.i64(5);
    const std::int64_t price = stmt.i64(6);
    const std::int64_t net_cents = stmt.i64(7);

    BalanceState& state = replay[std::make_pair(wh, item)];
    LineAmounts& line = line_amounts[line_id];
    std::int64_t amount = stored_amount;
    if (qty > 0) {
      amount = positive_amount(biz_type, qty, price, net_cents, cost_basis_net, state, line,
                               stored_amount);
    } else if (qty < 0) {
      amount = negative_amount(biz_type, qty, price, net_cents, cost_basis_net, state, line,
                               stored_amount);
    }
    state.qty += qty;
    state.amount += amount;
  }
}

void collect_differences(const ReplayMap& replay, const BookMap& book,
                         const ItemNameMap& item_names,
                         const std::map<std::int64_t, std::string>& warehouse_names,
                         CostRecalcResult& result) {
  std::map<BalanceKey, bool> keys;
  for (const auto& [key, state] : replay) {
    (void)state;
    keys[key] = true;
  }
  for (const auto& [key, value] : book) {
    (void)value;
    keys[key] = true;
  }

  result.item_count = static_cast<std::int64_t>(keys.size());
  for (const auto& [key, present] : keys) {
    (void)present;
    const auto replay_it = replay.find(key);
    const BalanceState state = replay_it == replay.end() ? BalanceState{} : replay_it->second;
    const auto book_it = book.find(key);
    const BookBalance current = book_it == book.end() ? BookBalance{} : book_it->second;
    const std::int64_t qty_diff = state.qty - current.qty;
    const std::int64_t amount_diff = state.amount - current.amount;
    if (qty_diff == 0 && amount_diff == 0) {
      continue;
    }
    CostRecalcRow row;
    row.item_id = key.second;
    row.warehouse_id = key.first;
    const auto item_it = item_names.find(key.second);
    if (item_it != item_names.end()) {
      row.item_code = item_it->second.first;
      row.item_name = item_it->second.second;
    }
    const auto warehouse_it = warehouse_names.find(key.first);
    if (warehouse_it != warehouse_names.end()) {
      row.warehouse_name = warehouse_it->second;
    }
    row.book_qty = current.qty;
    row.book_amount_cents = current.amount;
    row.replay_qty = state.qty;
    row.replay_amount_cents = state.amount;
    row.qty_diff = qty_diff;
    row.amount_diff_cents = amount_diff;
    if (qty_diff != 0) ++result.qty_difference_count;
    result.differences.push_back(std::move(row));
  }
  result.difference_count = static_cast<std::int64_t>(result.differences.size());
}

}  // namespace

CostRecalcResult CostRecalcService::recalculate(std::int64_t item_id,
                                                std::int64_t warehouse_id) const {
  CostRecalcResult result;
  ReplayMap replay;
  BookMap book;
  LineAmountMap line_amounts;
  ItemNameMap item_names;
  std::map<std::int64_t, std::string> warehouse_names;
  bool cost_basis_net = false;

  db_.read([&](Conn& conn) {
    load_meta(conn, cost_basis_net, item_names, warehouse_names);
    load_book(conn, item_id, warehouse_id, book);
    replay_ledger(conn, item_id, warehouse_id, cost_basis_net, replay, line_amounts, result);
  });

  collect_differences(replay, book, item_names, warehouse_names, result);
  return result;
}

}  // namespace xiaotu
