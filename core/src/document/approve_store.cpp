// 审核所需表头/明细读取与审核状态更新。

#include "approve_store.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/error.h"

namespace xiaotu::document_internal::approve_store {

void read_approve_header(Conn& conn, std::int64_t doc_id, DocHeaderState& state) {
  Stmt header(conn, "SELECT doc_type, status, warehouse_id, doc_date, customer, partner_id, doc_no,"
                    " target_warehouse_id, customer_id, biz_category, salesperson_id, version"
                    " FROM doc_header WHERE id = ?;");
  header.bind(1, doc_id);
  if (!header.step()) {
    throw AppError("NOT_FOUND", "单据不存在");
  }
  state.doc_type = header.text(0);
  state.status = header.text(1);
  state.warehouse_id = header.i64(2);
  state.doc_date = header.text(3);
  state.customer = header.text(4);
  state.partner_id = header.i64(5);
  state.doc_no = header.text(6);
  state.target_warehouse_id = header.i64(7);
  state.customer_id = header.i64(8);
  state.biz_category = header.text(9);
  state.salesperson_id = header.i64(10);
  state.version = header.i64(11);
}

std::vector<std::int64_t> load_lines_for_approve(Conn& conn, std::int64_t doc_id,
                                                 std::vector<DocLineInput>& lines) {
  std::vector<std::int64_t> line_ids;
  Stmt stmt(conn, "SELECT id, item_id, qty, price_cents, warehouse_id, adjust_cents,"
                  " adjust_reason, tax_rate_bp, price_includes_tax, net_cents"
                  " FROM doc_line WHERE doc_id = ? ORDER BY line_no;");
  stmt.bind(1, doc_id);
  while (stmt.step()) {
    line_ids.push_back(stmt.i64(0));
    lines.push_back(DocLineInput{.item_id = stmt.i64(1),
                                 .qty = stmt.i64(2),
                                 .price_cents = stmt.i64(3),
                                 .warehouse_id = stmt.i64(4),
                                 .adjust_cents = stmt.i64(5),
                                 .adjust_reason = stmt.text(6),
                                 .tax_rate_bp = stmt.i64(7),
                                 .price_includes_tax = stmt.i64(8) != 0,
                                 .net_cents = stmt.i64(9)});
  }
  return line_ids;
}

void approve_header(Conn& conn, std::int64_t doc_id, const ValidatedDoc& validated,
                    std::string_view approved_at, std::string_view approved_by,
                    std::int64_t expected_version) {
  const std::string guard = expected_version >= 0 ? " AND version = ?" : "";
  Stmt update(conn,
              "UPDATE doc_header SET status = 'APPROVED', total_qty = ?, total_amount_cents = ?,"
              " salesperson_id = ?, salesperson_name = ?, approved_at = ?, approved_by = ?,"
              " version = version + 1 WHERE id = ?" +
                  guard + ";");
  update.bind(1, validated.total_qty)
      .bind(2, validated.total_amount)
      .bind(3, validated.salesperson_id)
      .bind(4, validated.salesperson_name)
      .bind(5, approved_at)
      .bind(6, approved_by)
      .bind(7, doc_id);
  if (expected_version >= 0) {
    update.bind(8, expected_version);
  }
  update.run();
  if (conn.changes() == 0) {
    throw AppError("VERSION_CONFLICT", "单据已被他人修改，请刷新后重试");
  }
}

} // namespace xiaotu::document_internal::approve_store
