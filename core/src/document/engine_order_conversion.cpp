// 订单下推与关闭：订单状态校验、数量分配、下游单据生成和占用回写。

#include "post_internal.h"

#include "document_writer.h"
#include "order_store.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "xiaotu/audit.h"
#include "xiaotu/db.h"
#include "xiaotu/doc_number.h"
#include "xiaotu/error.h"
#include "xiaotu/ids.h"
#include "xiaotu/log.h"
#include "xiaotu/qty.h"

namespace xiaotu {
namespace {

using document_internal::OrderHeaderState;
using document_internal::OrderLineRow;
using document_internal::ValidatedDoc;

using Allocation = std::pair<std::int64_t, std::int64_t>;

struct ConversionPlan {
  DocInput downstream;
  std::vector<Allocation> allocations;
  std::int64_t converted_total = 0;
};

bool replay_conversion(Conn& conn, const OrderConvertInput& input, std::int64_t order_id,
                       OrderConversion& result) {
  std::int64_t replay_version = 0;
  if (!document_internal::document_writer::find_doc_by_request(
          conn, input.request_id, result.doc_id, result.doc_no, replay_version)) {
    return false;
  }
  document_internal::order_store::find_order_status(conn, order_id, result.order_status);
  return true;
}

const DocumentDefinition& validate_order_for_conversion(const OrderHeaderState& order) {
  const DocumentDefinition* order_definition = find_document_definition(order.doc_type);
  if (order_definition == nullptr || order_definition->role != DocumentRole::Order) {
    throw AppError("INVALID_INPUT", "该单据不是订单");
  }
  if (order_definition->order_converts_to.empty()) {
    throw AppError("INVALID_INPUT", "该订单未配置下推目标");
  }
  if (order.status != "APPROVED") {
    throw AppError("INVALID_STATUS", "只有已确认的订单可以下推");
  }
  if (order.order_status == "CONVERTED") {
    throw AppError("INVALID_STATUS", "订单已全部下推");
  }
  if (order.order_status == "CLOSED") {
    throw AppError("INVALID_STATUS", "订单已关闭，不能再下推");
  }
  if (order.order_status != "CONFIRMED") {
    throw AppError("INVALID_STATUS", "请先确认订单");
  }
  return *order_definition;
}

DocInput make_downstream_input(const OrderConvertInput& input, const OrderHeaderState& order,
                               const DocumentDefinition& order_definition,
                               const DocumentDefinition& downstream_definition) {
  DocInput downstream;
  downstream.doc_type = downstream_definition.doc_type;
  downstream.warehouse_id = input.warehouse_id > 0 ? input.warehouse_id : order.warehouse_id;
  downstream.doc_date = input.doc_date;
  // 销售订单的往来方在 customer_id，采购订单在 partner_id；`customer` 列统一存名称快照。
  downstream.partner_id =
      order_definition.partner_kind == PartnerKind::Customer ? order.customer_id : order.partner_id;
  downstream.partner = order.customer;
  // 下推出的销售出库沿用订单上的业务员，避免业绩归属丢失。
  downstream.salesperson_id = order.salesperson_id;
  // 备注只做一次快照复制：不拼来源单号，后续订单再改不影响已生成单据。
  // 目标单仍是普通单据，备注走同一套 200 字符校验。
  downstream.remark = order.remark;
  // 幂等键随下游单据头落库，重放时由 find_doc_by_request 命中。
  downstream.request_id = input.request_id;
  return downstream;
}

const OrderLineRow& find_order_line(const std::vector<OrderLineRow>& order_lines,
                                    std::int64_t order_line_id) {
  const auto found =
      std::find_if(order_lines.begin(), order_lines.end(),
                   [&](const OrderLineRow& line) { return line.id == order_line_id; });
  if (found == order_lines.end()) {
    throw AppError("INVALID_INPUT", "订单行不存在：" + std::to_string(order_line_id));
  }
  return *found;
}

void append_allocation(ConversionPlan& plan, const OrderConvertLine& allocation,
                       const std::vector<OrderLineRow>& order_lines) {
  const OrderLineRow& found = find_order_line(order_lines, allocation.order_line_id);
  if (allocation.qty <= 0) {
    throw AppError("INVALID_INPUT", "下推数量必须大于 0");
  }
  const bool duplicate =
      std::any_of(plan.allocations.begin(), plan.allocations.end(),
                  [&](const auto& item) { return item.first == allocation.order_line_id; });
  if (duplicate) {
    throw AppError("INVALID_INPUT", "同一订单行不能重复提交");
  }
  if (found.converted_qty + allocation.qty > found.qty) {
    throw AppError("ORDER_QTY_EXCEEDED", "下推数量超过订单剩余数量：" + qty_text(allocation.qty) +
                                             " > " + qty_text(found.qty - found.converted_qty));
  }
  plan.downstream.lines.push_back(DocLineInput{
      .item_id = found.item_id,
      .qty = allocation.qty,
      .price_cents = allocation.price_cents >= 0 ? allocation.price_cents : found.price_cents,
      .source_order_line_id = found.id});
  plan.allocations.emplace_back(allocation.order_line_id, allocation.qty);
  plan.converted_total += allocation.qty;
}

ConversionPlan build_conversion_plan(const OrderConvertInput& input, const OrderHeaderState& order,
                                     const std::vector<OrderLineRow>& order_lines,
                                     const DocumentDefinition& order_definition,
                                     const DocumentDefinition& downstream_definition) {
  ConversionPlan plan;
  plan.downstream = make_downstream_input(input, order, order_definition, downstream_definition);
  for (const OrderConvertLine& allocation : input.lines) {
    append_allocation(plan, allocation, order_lines);
  }
  return plan;
}

void create_downstream_document(Conn& conn, const OrderConvertInput& input,
                                const DocumentDefinition& downstream_definition,
                                const std::string& credit_limit_mode, ConversionPlan& plan,
                                OrderConversion& result) {
  ValidatedDoc validated = document_internal::validate_document(conn, plan.downstream,
                                                                downstream_definition, true, true);
  result.doc_id = next_id();
  // 下推直接生成已审核出库单并挂应收，信用额度必须与手工审核同口径卡住。
  document_internal::enforce_credit_limit(conn, downstream_definition, plan.downstream, validated,
                                          result.doc_id, input.confirm_credit, credit_limit_mode);
  result.doc_no = allocate_doc_no(conn, downstream_definition.doc_no_prefix, validated.doc_date);
  document_internal::document_writer::insert_header(
      conn, result.doc_id, result.doc_no, downstream_definition.doc_type,
      downstream_definition.partner_kind, plan.downstream,
      document_internal::header_warehouse_id(downstream_definition, plan.downstream), validated,
      true, "");
  const std::vector<std::int64_t> line_ids = document_internal::document_writer::insert_lines(
      conn, result.doc_id, plan.downstream.lines, false);
  document_internal::apply_stock_moves(
      conn, downstream_definition, result.doc_id, plan.downstream.warehouse_id,
      plan.downstream.target_warehouse_id, validated.biz_time, plan.downstream.lines, line_ids);
  document_internal::create_ar_ap_entry(conn, downstream_definition, plan.downstream, validated,
                                        result.doc_id, result.doc_no);
}

void convert_order_in_tx(Conn& conn, std::int64_t order_id, const OrderConvertInput& input,
                         const std::string& credit_limit_mode, OrderConversion& result) {
  // 幂等：同一个 request_id 只生成一张下游单据，重复提交直接返回首次创建的那张。
  // 必须放在 enforce_document_quota 之前，避免回放时误扣配额。
  if (replay_conversion(conn, input, order_id, result))
    return;
  if (input.request_id.empty()) {
    log_warn("下推未带 request_id（无幂等键）: order_id=" + std::to_string(order_id));
  }
  document_internal::enforce_document_quota(conn);
  OrderHeaderState order;
  document_internal::order_store::read_order_header(conn, order_id, order);
  const DocumentDefinition& order_definition = validate_order_for_conversion(order);
  const std::vector<OrderLineRow> order_lines =
      document_internal::order_store::load_order_lines(conn, order_id);

  const DocumentDefinition* downstream_definition =
      find_document_definition(order_definition.order_converts_to);
  if (downstream_definition == nullptr) {
    throw AppError("UNKNOWN_DOC_TYPE",
                   "下推目标单据定义缺失: " + order_definition.order_converts_to);
  }

  ConversionPlan plan =
      build_conversion_plan(input, order, order_lines, order_definition, *downstream_definition);
  create_downstream_document(conn, input, *downstream_definition, credit_limit_mode, plan, result);

  for (const auto& allocation : plan.allocations) {
    document_internal::order_store::increment_converted_qty(conn, allocation.first,
                                                            allocation.second);
  }
  const std::int64_t remaining =
      document_internal::order_store::count_unconverted_lines(conn, order_id);
  result.order_status = remaining == 0 ? "CONVERTED" : "CONFIRMED";
  document_internal::order_store::update_order_status(conn, order_id, result.order_status);

  audit_write(conn, "convert_order", "document", order_id, order.doc_no,
              "{\"out_doc_id\":" + std::to_string(result.doc_id) + ",\"out_doc_no\":\"" +
                  result.doc_no + "\",\"qty\":\"" + qty_text(plan.converted_total) + "\"}");
}

} // namespace

OrderConversion DocumentEngine::convert_order(std::int64_t order_id,
                                              const OrderConvertInput& input) {
  if (input.lines.empty()) {
    throw AppError("INVALID_INPUT", "请选择要下推的订单行");
  }

  OrderConversion result;
  db_.write(
      [&](Conn& conn) { convert_order_in_tx(conn, order_id, input, credit_limit_mode_, result); });
  return result;
}

void DocumentEngine::close_order(std::int64_t order_id) {
  db_.write([&](Conn& conn) {
    OrderHeaderState order;
    document_internal::order_store::read_close_order_header(conn, order_id, order);
    const DocumentDefinition* definition = find_document_definition(order.doc_type);
    if (definition == nullptr || definition->role != DocumentRole::Order) {
      throw AppError("INVALID_INPUT", "该单据不是销售订单");
    }
    if (order.status != "APPROVED") {
      throw AppError("INVALID_STATUS", "只有已确认的订单可以关闭");
    }
    if (order.order_status == "CLOSED") {
      return;
    }
    if (order.order_status == "CONVERTED") {
      throw AppError("INVALID_STATUS", "订单已全部转出，无需关闭");
    }
    document_internal::order_store::close_order_status(conn, order_id);
    audit_write(conn, "close_order", "document", order_id, order.doc_no);
  });
}

} // namespace xiaotu
