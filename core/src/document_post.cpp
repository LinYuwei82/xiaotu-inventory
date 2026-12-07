// 单据保存即审核与草稿审核：事务边界、校验、审计顺序由本 TU 编排。

#include "document_internal.h"
#include "document/approve_store.h"
#include "document/document_writer.h"
#include "document/order_store.h"
#include "document/post_internal.h"

#include <cstdint>
#include <string>
#include <vector>

#include "xiaotu/audit.h"
#include "xiaotu/context.h"
#include "xiaotu/crud.h"
#include "xiaotu/db.h"
#include "xiaotu/doc_number.h"
#include "xiaotu/error.h"
#include "xiaotu/ids.h"
#include "xiaotu/log.h"

namespace xiaotu {

using namespace document_internal;

DocumentEngine::Created DocumentEngine::save_and_approve(const DocInput& input,
                                                         bool confirm_credit) {
  const DocumentDefinition* definition = find_document_definition(input.doc_type);
  if (definition == nullptr) {
    throw AppError("UNKNOWN_DOC_TYPE", "未知单据类型: " + input.doc_type);
  }

  Created created;
  db_.write_durable([&](Conn& conn) {
    // 幂等：同一个 request_id 只生成一张单据，重复提交直接返回首次创建的那张。
    if (document_writer::find_doc_by_request(conn, input.request_id, created.id, created.doc_no,
                                             created.version)) {
      return;
    }
    if (input.request_id.empty()) {
      log_warn("保存单据未带 request_id（无幂等键）: doc_type=" + input.doc_type);
    }
    enforce_document_quota(conn);
    const ValidatedDoc validated = validate_document(conn, input, *definition, true, true);
    created.id = next_id();
    enforce_credit_limit(conn, *definition, input, validated, created.id, confirm_credit,
                         credit_limit_mode_);
    created.doc_no = allocate_doc_no(conn, definition->doc_no_prefix, validated.doc_date);
    document_writer::insert_header(conn, created.id, created.doc_no, definition->doc_type,
                                   definition->partner_kind, input,
                                   header_warehouse_id(*definition, input), validated, true,
                                   definition->role == DocumentRole::Order ? "CONFIRMED" : "");
    document_writer::bump_header_version(conn, created.id);
    created.version = 1;
    // 明细税额在落库时解析；用可变副本承载净额，审核时按成本口径直接取用。
    std::vector<DocLineInput> lines = input.lines;
    const std::vector<std::int64_t> line_ids = document_writer::insert_lines(
        conn, created.id, lines, definition->stock_mode == StockMode::CostAdjust);
    if (definition->affects_stock) {
      apply_stock_moves(conn, *definition, created.id, input.warehouse_id,
                        input.target_warehouse_id, validated.biz_time, lines, line_ids);
    }
    if (definition->on_approve) {
      definition->on_approve(conn, created.id);
    }
    create_ar_ap_entry(conn, *definition, input, validated, created.id, created.doc_no);
    audit_write(conn, "approve", "document", created.id, created.doc_no,
                doc_detail(definition->doc_type, validated));
  });
  return created;
}

void DocumentEngine::approve(std::int64_t doc_id, bool confirm_credit,
                             std::int64_t expected_version) {
  db_.write_durable([&](Conn& conn) {
    DocInput input;
    DocHeaderState header;
    approve_store::read_approve_header(conn, doc_id, header);
    input.doc_type = header.doc_type;
    input.warehouse_id = header.warehouse_id;
    input.doc_date = header.doc_date;
    input.partner = header.customer;
    input.target_warehouse_id = header.target_warehouse_id;
    input.biz_category = header.biz_category;
    input.salesperson_id = header.salesperson_id;
    // 先判版本再判状态：并发审核时第二个请求应看到「已被他人修改」，
    // 而不是含糊的「只有草稿可以审核」。
    ensure_doc_version(doc_id, header.version, expected_version, "approve");
    if (header.status != "DRAFT") {
      throw AppError("INVALID_STATUS", "只有草稿可以审核");
    }
    const DocumentDefinition* definition = find_document_definition(input.doc_type);
    if (definition == nullptr) {
      throw AppError("UNKNOWN_DOC_TYPE", "未知单据类型: " + input.doc_type);
    }
    input.partner_id =
        definition->partner_kind == PartnerKind::Customer ? header.customer_id : header.partner_id;

    const std::vector<std::int64_t> line_ids =
        approve_store::load_lines_for_approve(conn, doc_id, input.lines);

    const ValidatedDoc validated = validate_document(conn, input, *definition, true, true);
    enforce_credit_limit(conn, *definition, input, validated, doc_id, confirm_credit,
                         credit_limit_mode_);
    if (definition->affects_stock) {
      apply_stock_moves(conn, *definition, doc_id, input.warehouse_id, input.target_warehouse_id,
                        validated.biz_time, input.lines, line_ids);
    }
    const AuditStamp stamp = audit_stamp();
    approve_store::approve_header(conn, doc_id, validated, stamp.at, stamp.by, expected_version);
    if (definition->role == DocumentRole::Order) {
      order_store::confirm_order(conn, doc_id);
    }
    if (definition->on_approve) {
      definition->on_approve(conn, doc_id);
    }
    create_ar_ap_entry(conn, *definition, input, validated, doc_id, header.doc_no);
    audit_write(conn, "approve", "document", doc_id, header.doc_no,
                doc_detail(definition->doc_type, validated));
  });
}

} // namespace xiaotu
