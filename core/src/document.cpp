#include "xiaotu/document.h"

#include "document_internal.h"
#include "document/detail_query.h"
#include "document/document_writer.h"
#include "document/draft_store.h"
#include "document/list_query.h"
#include "xiaotu/audit.h"
#include "xiaotu/db.h"
#include "xiaotu/doc_number.h"
#include "xiaotu/error.h"
#include "xiaotu/ids.h"
#include "xiaotu/log.h"
#include "xiaotu/qty.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace xiaotu {

using namespace document_internal;

std::int64_t moving_average_cost(std::int64_t qty, std::int64_t /*price_cents*/,
                                 std::int64_t balance_qty, std::int64_t balance_amount) {
  if (balance_qty <= 0 || balance_amount <= 0) {
    return 0;
  }
  const std::int64_t cost = (balance_amount * qty + balance_qty / 2) / balance_qty;
  return std::clamp<std::int64_t>(cost, 0, balance_amount);
}

const DocumentDefinition* find_document_definition(std::string_view doc_type) {
  for (const auto& definition : document_definitions()) {
    if (definition.doc_type == doc_type) {
      return &definition;
    }
  }
  return nullptr;
}

namespace document_internal {

std::int64_t header_warehouse_id(const DocumentDefinition& definition, const DocInput& input) {
  // 成本调整单的仓库在明细行；表头取第一行仓库，仅用于满足历史表结构。
  if (definition.stock_mode == StockMode::CostAdjust && input.warehouse_id == 0 &&
      !input.lines.empty()) {
    return input.lines.front().warehouse_id;
  }
  return input.warehouse_id;
}

} // namespace document_internal

DocumentEngine::Created DocumentEngine::save_draft(const DocInput& input) {
  const DocumentDefinition* definition = find_document_definition(input.doc_type);
  if (definition == nullptr) {
    throw AppError("UNKNOWN_DOC_TYPE", "未知单据类型: " + input.doc_type);
  }

  Created created;
  db_.write([&](Conn& conn) {
    // 幂等：重复提交返回首次创建的草稿。
    if (document_writer::find_doc_by_request(conn, input.request_id, created.id, created.doc_no,
                                             created.version)) {
      return;
    }
    if (input.request_id.empty()) {
      log_warn("保存草稿未带 request_id（无幂等键）: doc_type=" + input.doc_type);
    }
    enforce_document_quota(conn);
    const ValidatedDoc validated = validate_document(conn, input, *definition, false, false);
    created.id = next_id();
    created.doc_no = allocate_doc_no(conn, definition->doc_no_prefix, validated.doc_date);
    document_writer::insert_header(conn, created.id, created.doc_no, definition->doc_type,
                                   definition->partner_kind, input,
                                   header_warehouse_id(*definition, input), validated, false, "");
    std::vector<DocLineInput> lines = input.lines;
    document_writer::insert_lines(conn, created.id, lines,
                                  definition->stock_mode == StockMode::CostAdjust);
    audit_write(conn, "save_draft", "document", created.id, created.doc_no,
                doc_detail(definition->doc_type, validated));
  });
  return created;
}

void DocumentEngine::update_draft(std::int64_t doc_id, const DocInput& input) {
  const DocumentDefinition* definition = find_document_definition(input.doc_type);
  if (definition == nullptr) {
    throw AppError("UNKNOWN_DOC_TYPE", "未知单据类型: " + input.doc_type);
  }

  db_.write([&](Conn& conn) {
    DocHeaderState header;
    draft_store::read_draft_header(conn, doc_id, header);
    if (header.status != "DRAFT") {
      throw AppError("INVALID_STATUS", "只有草稿可以编辑");
    }
    if (header.doc_type != definition->doc_type) {
      throw AppError("INVALID_INPUT", "不能修改单据类型");
    }
    ensure_doc_version(doc_id, header.version, input.version, "update_draft");

    // 成本调整单的表头仓库由明细行决定（与 save_draft 共用同一规则），
    // 前端表头传 0 时不能直接写库，否则违反 warehouse 外键。
    DocInput effective = input;
    effective.warehouse_id = header_warehouse_id(*definition, input);

    const ValidatedDoc validated = validate_document(conn, effective, *definition, false, false);
    draft_store::update_draft_header(conn, doc_id, effective, validated, definition->partner_kind);
    draft_store::delete_doc_lines(conn, doc_id);
    std::vector<DocLineInput> lines = input.lines;
    document_writer::insert_lines(conn, doc_id, lines,
                                  definition->stock_mode == StockMode::CostAdjust);
    audit_write(conn, "update_draft", "document", doc_id, header.doc_no,
                doc_detail(header.doc_type, validated));
  });
}

void DocumentEngine::delete_draft(std::int64_t doc_id, std::int64_t expected_version) {
  db_.write([&](Conn& conn) {
    DocHeaderState header;
    draft_store::read_delete_draft_header(conn, doc_id, header);
    if (header.status != "DRAFT") {
      throw AppError("INVALID_STATUS", "只有草稿可以删除");
    }
    ensure_doc_version(doc_id, header.version, expected_version, "delete_draft");
    draft_store::delete_doc_lines(conn, doc_id);
    if (expected_version >= 0) {
      draft_store::delete_header_guarded(conn, doc_id, expected_version);
    } else {
      draft_store::delete_header(conn, doc_id);
    }
    audit_write(conn, "delete_draft", "document", doc_id, header.doc_no);
  });
}

DocDetail DocumentEngine::detail(std::int64_t doc_id) {
  DocDetail detail;
  db_.read([&](Conn& conn) {
    detail_query::load_detail_header(conn, doc_id, detail);
    detail_query::load_detail_lines(conn, doc_id, detail.lines);
    for (const auto& line : detail.lines) {
      detail.total_net_cents += line.net_cents;
      detail.total_tax_cents += line.tax_cents;
    }
    detail.total_with_tax_cents = detail.total_net_cents + detail.total_tax_cents;
  });
  return detail;
}

std::vector<DocSummary> DocumentEngine::list(std::string_view doc_type, int limit) {
  if (find_document_definition(doc_type) == nullptr) {
    throw AppError("UNKNOWN_DOC_TYPE", "未知单据类型: " + std::string(doc_type));
  }

  std::vector<DocSummary> documents;
  db_.read([&](Conn& conn) { documents = list_query::load_doc_summaries(conn, doc_type, limit); });
  return documents;
}

DocListPage DocumentEngine::list_page(const DocListQuery& query) {
  if (find_document_definition(query.doc_type) == nullptr) {
    throw AppError("UNKNOWN_DOC_TYPE", "未知单据类型: " + query.doc_type);
  }

  DocListPage result;
  result.page = query.page < 1 ? 1 : query.page;
  result.page_size = query.page_size < 1 ? 20 : std::min(query.page_size, 100);

  const std::int64_t offset =
      static_cast<std::int64_t>(result.page - 1) * static_cast<std::int64_t>(result.page_size);
  db_.read([&](Conn& conn) {
    list_query::load_doc_page(conn, query, result.page_size, offset, result);
  });
  return result;
}

} // namespace xiaotu
