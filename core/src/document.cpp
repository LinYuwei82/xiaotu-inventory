#include "xiaotu/document.h"

#include "document_internal.h"
#include "xiaotu/audit.h"
#include "xiaotu/db.h"
#include "xiaotu/doc_number.h"
#include "xiaotu/error.h"
#include "xiaotu/ids.h"
#include "xiaotu/log.h"
#include "xiaotu/qty.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace xiaotu {
namespace {

// 入库/退货：按单价入账（采购入库、采购退货与其他入库共用同一取值路径）。
// 含税口径取价税合计；不含税口径取行净额，含税单的差额正好是税额。
std::int64_t amount_by_unit_price(const DocLineInput& line, std::int64_t /*balance_qty*/,
                                  std::int64_t /*balance_amount*/, CostBasis basis) {
  if (basis == CostBasis::Net) {
    return line.net_cents;
  }
  return mul_qty_price(line.qty, line.price_cents);
}

// 移动加权平均：与成本方法无关，两种口径下都按结存金额比例结转。
std::int64_t moving_average_hook(const DocLineInput& line, std::int64_t balance_qty,
                                 std::int64_t balance_amount, CostBasis /*basis*/) {
  return moving_average_cost(line.qty, line.price_cents, balance_qty, balance_amount);
}

}  // namespace

using namespace document_internal;

std::int64_t moving_average_cost(std::int64_t qty, std::int64_t /*price_cents*/,
                                 std::int64_t balance_qty, std::int64_t balance_amount) {
  if (balance_qty <= 0 || balance_amount <= 0) {
    return 0;
  }
  const std::int64_t cost = (balance_amount * qty + balance_qty / 2) / balance_qty;
  return std::clamp<std::int64_t>(cost, 0, balance_amount);
}

const std::vector<DocumentDefinition>& document_definitions() {
  static const std::vector<DocumentDefinition> definitions = {
      // 销售出库：保存即审核，出库方向，成本走移动加权平均，取价方式为手工录入。
      DocumentDefinition{
          .doc_type = "SAL_OUT",
          .doc_no_prefix = "XSCK",
          .stock_mode = StockMode::Out,
          .affects_stock = true,
          .partner_kind = PartnerKind::Customer,
          .finance_direction = 1,
          .finance_red = false,
          .price_source = PriceSource::Manual,
          .cost_hook = moving_average_hook,
          .on_approve = nullptr,
          .on_reverse = nullptr,
      },
      // 采购入库的定义先落位（M1 接入，不改流程代码）。
      DocumentDefinition{
          .doc_type = "PUR_IN",
          .doc_no_prefix = "CGRK",
          .stock_mode = StockMode::In,
          .affects_stock = true,
          .partner_kind = PartnerKind::Supplier,
          .finance_direction = -1,
          .finance_red = false,
          .price_source = PriceSource::Manual,
          .cost_hook = amount_by_unit_price,
          .on_approve = nullptr,
          .on_reverse = nullptr,
      },
      // 采购退货：出库方向，按录入退货单价冲减库存金额（供应商退款口径）。
      DocumentDefinition{
          .doc_type = "PUR_RET",
          .doc_no_prefix = "CGTH",
          .stock_mode = StockMode::Out,
          .affects_stock = true,
          .partner_kind = PartnerKind::Supplier,
          .finance_direction = -1,
          .finance_red = true,
          .price_source = PriceSource::Manual,
          .cost_hook = amount_by_unit_price,
          .on_approve = nullptr,
          .on_reverse = nullptr,
      },
      // 销售退货：入库方向。本版未做「退货关联原销售单」，成本按退货时的移动
      // 加权成本冲回（与出库同一套成本口径），不使用单据上的销售单价。
      DocumentDefinition{
          .doc_type = "SAL_RET",
          .doc_no_prefix = "XSTH",
          .stock_mode = StockMode::In,
          .affects_stock = true,
          .partner_kind = PartnerKind::Customer,
          .finance_direction = 1,
          .finance_red = true,
          .price_source = PriceSource::Manual,
          .cost_hook = moving_average_hook,
          .on_approve = nullptr,
          .on_reverse = nullptr,
      },
      // 调拨：源仓按移动加权平均出库，目标仓按同一成本入库。
      DocumentDefinition{
          .doc_type = "STK_TRF",
          .doc_no_prefix = "DBD",
          .stock_mode = StockMode::Transfer,
          .affects_stock = true,
          .price_source = PriceSource::Manual,
          .cost_hook = nullptr,
          .on_approve = nullptr,
          .on_reverse = nullptr,
      },
      // 盘点：明细数量为实盘数，审核时按差额生成调整流水。
      DocumentDefinition{
          .doc_type = "STK_CNT",
          .doc_no_prefix = "PDD",
          .stock_mode = StockMode::Stocktake,
          .affects_stock = true,
          .price_source = PriceSource::Manual,
          .cost_hook = nullptr,
          .on_approve = nullptr,
          .on_reverse = nullptr,
      },
      // 成本调整：不改数量，只按明细行仓库调整结存金额；审核权限仅 cost.adjust。
      DocumentDefinition{
          .doc_type = "CST_ADJ",
          .doc_no_prefix = "CBTZ",
          .stock_mode = StockMode::CostAdjust,
          .affects_stock = true,
          .price_source = PriceSource::Manual,
          .cost_hook = nullptr,
          .on_approve = nullptr,
          .on_reverse = nullptr,
          .write_permission = "cost.adjust",
      },
      // 销售订单：只做需求确认与转出库来源，不占库存、不写流水、不产生往来。
      DocumentDefinition{
          .doc_type = "SAL_ORDER",
          .doc_no_prefix = "XSDD",
          .stock_mode = StockMode::None,
          .affects_stock = false,
          .role = DocumentRole::Order,
          .partner_kind = PartnerKind::Customer,
          .finance_direction = 0,
          .finance_red = false,
          .price_source = PriceSource::Manual,
          .cost_hook = nullptr,
          .order_converts_to = "SAL_OUT",
          .on_approve = nullptr,
          .on_reverse = nullptr,
      },
      // 采购订单：只做需求确认与转入库来源，不占库存、不写流水、不产生往来。
      DocumentDefinition{
          .doc_type = "PUR_ORDER",
          .doc_no_prefix = "CGDD",
          .stock_mode = StockMode::None,
          .affects_stock = false,
          .role = DocumentRole::Order,
          .partner_kind = PartnerKind::Supplier,
          .finance_direction = 0,
          .finance_red = false,
          .price_source = PriceSource::Manual,
          .cost_hook = nullptr,
          .order_converts_to = "PUR_IN",
          .on_approve = nullptr,
          .on_reverse = nullptr,
      },
      // 其他入库：按录入单价增加库存金额，不绑定往来单位、不产生应收应付。
      DocumentDefinition{
          .doc_type = "OTH_IN",
          .doc_no_prefix = "QTRK",
          .stock_mode = StockMode::In,
          .affects_stock = true,
          .partner_kind = PartnerKind::None,
          .finance_direction = 0,
          .finance_red = false,
          .price_source = PriceSource::Manual,
          .cost_hook = amount_by_unit_price,
          .on_approve = nullptr,
          .on_reverse = nullptr,
      },
      // 其他出库：按当前移动加权平均结转成本，出库前校验可用库存，不产生往来。
      DocumentDefinition{
          .doc_type = "OTH_OUT",
          .doc_no_prefix = "QTCK",
          .stock_mode = StockMode::Out,
          .affects_stock = true,
          .partner_kind = PartnerKind::None,
          .finance_direction = 0,
          .finance_red = false,
          .price_source = PriceSource::Manual,
          .cost_hook = moving_average_hook,
          .on_approve = nullptr,
          .on_reverse = nullptr,
      },
  };
  return definitions;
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

}  // namespace document_internal

DocumentEngine::Created DocumentEngine::save_draft(const DocInput& input) {
  const DocumentDefinition* definition = find_document_definition(input.doc_type);
  if (definition == nullptr) {
    throw AppError("UNKNOWN_DOC_TYPE", "未知单据类型: " + input.doc_type);
  }

  Created created;
  db_.write([&](Conn& conn) {
    // 幂等：重复提交返回首次创建的草稿。
    if (DocumentRepository::find_doc_by_request(conn, input.request_id, created.id, created.doc_no,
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
    DocumentRepository::insert_header(conn, created.id, created.doc_no, definition->doc_type,
                                      definition->partner_kind, input,
                                      header_warehouse_id(*definition, input), validated, false, "");
    std::vector<DocLineInput> lines = input.lines;
    DocumentRepository::insert_lines(conn, created.id, lines,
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
    DocumentRepository::read_draft_header(conn, doc_id, header);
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
    DocumentRepository::update_draft_header(conn, doc_id, effective, validated,
                                            definition->partner_kind);
    DocumentRepository::delete_doc_lines(conn, doc_id);
    std::vector<DocLineInput> lines = input.lines;
    DocumentRepository::insert_lines(conn, doc_id, lines,
                                     definition->stock_mode == StockMode::CostAdjust);
    audit_write(conn, "update_draft", "document", doc_id, header.doc_no,
                doc_detail(header.doc_type, validated));
  });
}

void DocumentEngine::delete_draft(std::int64_t doc_id, std::int64_t expected_version) {
  db_.write([&](Conn& conn) {
    DocHeaderState header;
    DocumentRepository::read_delete_draft_header(conn, doc_id, header);
    if (header.status != "DRAFT") {
      throw AppError("INVALID_STATUS", "只有草稿可以删除");
    }
    ensure_doc_version(doc_id, header.version, expected_version, "delete_draft");
    DocumentRepository::delete_doc_lines(conn, doc_id);
    if (expected_version >= 0) {
      DocumentRepository::delete_header_guarded(conn, doc_id, expected_version);
    } else {
      DocumentRepository::delete_header(conn, doc_id);
    }
    audit_write(conn, "delete_draft", "document", doc_id, header.doc_no);
  });
}

DocDetail DocumentEngine::detail(std::int64_t doc_id) {
  DocDetail detail;
  db_.read([&](Conn& conn) {
    DocumentRepository::load_detail_header(conn, doc_id, detail);
    DocumentRepository::load_detail_lines(conn, doc_id, detail.lines);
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
  db_.read([&](Conn& conn) {
    documents = DocumentRepository::load_doc_summaries(conn, doc_type, limit);
  });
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
    DocumentRepository::load_doc_page(conn, query, result.page_size, offset, result);
  });
  return result;
}

}  // namespace xiaotu
