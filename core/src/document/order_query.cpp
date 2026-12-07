// 订单下推与关闭所需的表头、订单行读取。

#include "order_store.h"

#include <cstdint>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/error.h"

namespace xiaotu::document_internal::order_store {

void read_order_header(Conn& conn, std::int64_t order_id, OrderHeaderState& state) {
  Stmt header(conn, "SELECT doc_type, status, order_status, doc_no, warehouse_id, customer_id,"
                    " partner_id, customer, salesperson_id, remark FROM doc_header WHERE id = ?;");
  header.bind(1, order_id);
  if (!header.step()) {
    throw AppError("NOT_FOUND", "订单不存在");
  }
  state.doc_type = header.text(0);
  state.status = header.text(1);
  state.order_status = header.text(2);
  state.doc_no = header.text(3);
  state.warehouse_id = header.i64(4);
  state.customer_id = header.i64(5);
  state.partner_id = header.i64(6);
  state.customer = header.text(7);
  state.salesperson_id = header.i64(8);
  state.remark = header.text(9);
}

std::vector<OrderLineRow> load_order_lines(Conn& conn, std::int64_t order_id) {
  std::vector<OrderLineRow> order_lines;
  Stmt lines(conn, "SELECT id, item_id, qty, price_cents, converted_qty FROM doc_line"
                   " WHERE doc_id = ? ORDER BY line_no;");
  lines.bind(1, order_id);
  while (lines.step()) {
    order_lines.push_back(
        OrderLineRow{lines.i64(0), lines.i64(1), lines.i64(2), lines.i64(3), lines.i64(4)});
  }
  return order_lines;
}

void read_close_order_header(Conn& conn, std::int64_t order_id, OrderHeaderState& state) {
  Stmt header(conn, "SELECT doc_type, status, order_status, doc_no FROM doc_header WHERE id = ?;");
  header.bind(1, order_id);
  if (!header.step()) {
    throw AppError("NOT_FOUND", "订单不存在");
  }
  state.doc_type = header.text(0);
  state.status = header.text(1);
  state.order_status = header.text(2);
  state.doc_no = header.text(3);
}

} // namespace xiaotu::document_internal::order_store
