// 草稿读取、更新、明细替换与删除；版本条件保持原 SQL。

#include "draft_store.h"

#include <cstdint>
#include <string>

#include "xiaotu/db.h"
#include "xiaotu/error.h"

namespace xiaotu::document_internal::draft_store {

void read_draft_header(Conn& conn, std::int64_t doc_id, DocHeaderState& state) {
  Stmt header(conn, "SELECT status, doc_type, doc_no, version FROM doc_header WHERE id = ?;");
  header.bind(1, doc_id);
  if (!header.step()) {
    throw AppError("NOT_FOUND", "单据不存在");
  }
  state.status = header.text(0);
  state.doc_type = header.text(1);
  state.doc_no = header.text(2);
  state.version = header.i64(3);
}

void read_delete_draft_header(Conn& conn, std::int64_t doc_id, DocHeaderState& state) {
  Stmt header(conn, "SELECT status, doc_no, version FROM doc_header WHERE id = ?;");
  header.bind(1, doc_id);
  if (!header.step()) {
    throw AppError("NOT_FOUND", "单据不存在");
  }
  state.status = header.text(0);
  state.doc_no = header.text(1);
  state.version = header.i64(2);
}

void update_draft_header(Conn& conn, std::int64_t doc_id, const DocInput& input,
                         const ValidatedDoc& validated, PartnerKind partner_kind) {
  const std::string guard = input.version >= 0 ? " AND version = ?" : "";
  Stmt update(conn, "UPDATE doc_header SET doc_date = ?, warehouse_id = ?, target_warehouse_id = ?,"
                    " partner_id = ?, customer_id = ?, customer = ?, biz_category = ?,"
                    " salesperson_id = ?, salesperson_name = ?, total_qty = ?,"
                    " total_amount_cents = ?, remark = ?, version = version + 1 WHERE id = ?" +
                        guard + ";");
  const std::int64_t supplier_id = partner_kind == PartnerKind::Supplier ? input.partner_id : 0;
  const std::int64_t customer_id = partner_kind == PartnerKind::Customer ? input.partner_id : 0;
  update.bind(1, validated.doc_date)
      .bind(2, input.warehouse_id)
      .bind(3, input.target_warehouse_id)
      .bind(4, supplier_id)
      .bind(5, customer_id)
      .bind(6, validated.partner)
      .bind(7, validated.biz_category)
      .bind(8, validated.salesperson_id)
      .bind(9, validated.salesperson_name)
      .bind(10, validated.total_qty)
      .bind(11, validated.total_amount)
      .bind(12, input.remark)
      .bind(13, doc_id);
  if (input.version >= 0) {
    update.bind(14, input.version);
  }
  update.run();
  if (conn.changes() == 0) {
    throw AppError("VERSION_CONFLICT", "单据已被他人修改，请刷新后重试");
  }
}

void delete_doc_lines(Conn& conn, std::int64_t doc_id) {
  Stmt lines(conn, "DELETE FROM doc_line WHERE doc_id = ?;");
  lines.bind(1, doc_id).run();
}

void delete_header_guarded(Conn& conn, std::int64_t doc_id, std::int64_t expected_version) {
  Stmt header(conn, "DELETE FROM doc_header WHERE id = ? AND version = ?;");
  header.bind(1, doc_id).bind(2, expected_version).run();
  if (conn.changes() == 0) {
    throw AppError("VERSION_CONFLICT", "单据已被他人修改，请刷新后重试");
  }
}

void delete_header(Conn& conn, std::int64_t doc_id) {
  Stmt header(conn, "DELETE FROM doc_header WHERE id = ?;");
  header.bind(1, doc_id).run();
}

} // namespace xiaotu::document_internal::draft_store
