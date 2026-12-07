// 单据详情表头与明细的只读 DTO 映射。

#include "detail_query.h"

#include <cstdint>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/error.h"

namespace xiaotu::document_internal::detail_query {

void load_detail_header(Conn& conn, std::int64_t doc_id, DocDetail& detail) {
  Stmt header(conn, "SELECT id, doc_no, doc_type, doc_date, warehouse_id, target_warehouse_id,"
                    " partner_id, customer_id, customer, status, order_status, total_qty,"
                    " total_amount_cents, biz_category, salesperson_id, salesperson_name, version,"
                    " remark"
                    " FROM doc_header WHERE id = ?;");
  header.bind(1, doc_id);
  if (!header.step()) {
    throw AppError("NOT_FOUND", "单据不存在");
  }
  detail.id = header.i64(0);
  detail.doc_no = header.text(1);
  detail.doc_type = header.text(2);
  detail.doc_date = header.text(3);
  detail.warehouse_id = header.i64(4);
  detail.target_warehouse_id = header.i64(5);
  const std::int64_t supplier_id = header.i64(6);
  const std::int64_t customer_id = header.i64(7);
  detail.partner = header.text(8);
  detail.status = header.text(9);
  detail.order_status = header.text(10);
  detail.total_qty = header.i64(11);
  detail.total_amount_cents = header.i64(12);
  detail.biz_category = header.text(13);
  detail.salesperson_id = header.i64(14);
  detail.salesperson_name = header.text(15);
  detail.version = header.i64(16);
  detail.remark = header.text(17);
  const DocumentDefinition* definition = find_document_definition(detail.doc_type);
  detail.partner_id = definition != nullptr && definition->partner_kind == PartnerKind::Customer
                          ? customer_id
                          : supplier_id;
}

void load_detail_lines(Conn& conn, std::int64_t doc_id, std::vector<DocLineInput>& lines) {
  Stmt stmt(conn, "SELECT id, item_id, qty, price_cents, converted_qty, source_order_line_id,"
                  " warehouse_id, adjust_cents, adjust_reason, tax_rate_bp, price_includes_tax,"
                  " net_cents, tax_cents"
                  " FROM doc_line WHERE doc_id = ? ORDER BY line_no;");
  stmt.bind(1, doc_id);
  while (stmt.step()) {
    lines.push_back(DocLineInput{.item_id = stmt.i64(1),
                                 .qty = stmt.i64(2),
                                 .price_cents = stmt.i64(3),
                                 .id = stmt.i64(0),
                                 .converted_qty = stmt.i64(4),
                                 .warehouse_id = stmt.i64(6),
                                 .adjust_cents = stmt.i64(7),
                                 .adjust_reason = stmt.text(8),
                                 .source_order_line_id = stmt.i64(5),
                                 .tax_rate_bp = stmt.i64(9),
                                 .price_includes_tax = stmt.i64(10) != 0,
                                 .net_cents = stmt.i64(11),
                                 .tax_cents = stmt.i64(12)});
  }
}

} // namespace xiaotu::document_internal::detail_query
