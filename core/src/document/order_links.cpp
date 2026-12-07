// 订单行转换数量、订单状态与确认/关闭更新；不负责下推事务编排。

#include "order_store.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "xiaotu/db.h"

namespace xiaotu::document_internal::order_store {

// 反审核销售出库单时，把来源订单行的已转数量退回去；订单状态按剩余量重算。
std::vector<OrderLineLink> load_order_links(Conn& conn, std::int64_t doc_id) {
  std::vector<OrderLineLink> links;
  Stmt stmt(conn, "SELECT source_order_line_id, qty FROM doc_line"
                  " WHERE doc_id = ? AND source_order_line_id > 0;");
  stmt.bind(1, doc_id);
  while (stmt.step()) {
    links.push_back(OrderLineLink{stmt.i64(0), stmt.i64(1)});
  }
  return links;
}

void decrease_converted_qty(Conn& conn, std::int64_t order_line_id, std::int64_t qty) {
  Stmt dec(conn, "UPDATE doc_line SET converted_qty = MAX(converted_qty - ?, 0) WHERE id = ?;");
  dec.bind(1, qty).bind(2, order_line_id).run();
}

bool line_owner_doc_id(Conn& conn, std::int64_t line_id, std::int64_t& doc_id) {
  Stmt order(conn, "SELECT doc_id FROM doc_line WHERE id = ?;");
  order.bind(1, line_id);
  if (!order.step())
    return false;
  doc_id = order.i64(0);
  return true;
}

bool find_order_status(Conn& conn, std::int64_t doc_id, std::string& status) {
  Stmt stmt(conn, "SELECT order_status FROM doc_header WHERE id = ?;");
  stmt.bind(1, doc_id);
  if (!stmt.step())
    return false;
  status = stmt.text(0);
  return true;
}

std::int64_t count_unconverted_lines(Conn& conn, std::int64_t order_id) {
  std::int64_t remaining = 0;
  Stmt stmt(conn, "SELECT COUNT(*) FROM doc_line WHERE doc_id = ? AND converted_qty < qty;");
  stmt.bind(1, order_id);
  if (stmt.step())
    remaining = stmt.i64(0);
  return remaining;
}

void update_order_status(Conn& conn, std::int64_t order_id, std::string_view status) {
  Stmt update(conn, "UPDATE doc_header SET order_status = ? WHERE id = ?;");
  update.bind(1, status).bind(2, order_id).run();
}

void increment_converted_qty(Conn& conn, std::int64_t order_line_id, std::int64_t qty) {
  Stmt increment(conn, "UPDATE doc_line SET converted_qty = converted_qty + ? WHERE id = ?;");
  increment.bind(1, qty).bind(2, order_line_id).run();
}

void confirm_order(Conn& conn, std::int64_t doc_id) {
  // 订单的「审核」即确认；确认后不可再改单，只能转出库或关闭。
  Stmt confirm(conn, "UPDATE doc_header SET order_status = 'CONFIRMED' WHERE id = ?;");
  confirm.bind(1, doc_id).run();
}

void close_order_status(Conn& conn, std::int64_t doc_id) {
  Stmt update(conn, "UPDATE doc_header SET order_status = 'CLOSED' WHERE id = ?;");
  update.bind(1, doc_id).run();
}

} // namespace xiaotu::document_internal::order_store
