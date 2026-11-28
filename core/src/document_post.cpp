// 单据过账：保存即审核、审核、反审核、订单下推与关闭，以及库存过账算法。
// 本文件不写 SQL，读写一律走 document_persist.cpp 的 DocumentRepository。

#include "document_internal.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "xiaotu/audit.h"
#include "xiaotu/crud.h"
#include "xiaotu/doc_number.h"
#include "xiaotu/error.h"
#include "xiaotu/ids.h"
#include "xiaotu/log.h"
#include "xiaotu/qty.h"

namespace xiaotu {
namespace document_internal {
namespace {

// 负库存开关：按 app_setting 的显式 '1' 放行；任何其他值都按拒绝处理。
void apply_in_or_out(Conn& conn, const DocumentDefinition& definition, std::int64_t doc_id,
                     std::int64_t line_id, std::int64_t warehouse_id, const std::string& biz_time,
                     const DocLineInput& line) {
  const BalanceState balance = DocumentRepository::read_balance(conn, warehouse_id, line.item_id);
  const bool outgoing = definition.stock_mode == StockMode::Out;
  if (outgoing && !DocumentRepository::allow_negative_stock(conn)) {
    DocumentRepository::ensure_available(conn, warehouse_id, line.item_id, line.qty);
  }

  const CostBasis basis = current_cost_basis(conn);
  const std::int64_t cost =
      definition.cost_hook ? definition.cost_hook(line, balance.qty, balance.amount, basis) : 0;
  DocumentRepository::write_move(conn, definition.doc_type, doc_id, line_id, warehouse_id,
                                 line.item_id, biz_time, outgoing ? -line.qty : line.qty,
                                 outgoing ? -cost : cost);
}

// 调拨：源仓按移动加权平均出库，目标仓按同一成本入库，两侧同一事务。
void apply_transfer(Conn& conn, const DocumentDefinition& definition, std::int64_t doc_id,
                    std::int64_t line_id, std::int64_t warehouse_id,
                    std::int64_t target_warehouse_id, const std::string& biz_time,
                    const DocLineInput& line) {
  DocumentRepository::ensure_available(conn, warehouse_id, line.item_id, line.qty);
  const BalanceState source = DocumentRepository::read_balance(conn, warehouse_id, line.item_id);
  const std::int64_t cost =
      moving_average_cost(line.qty, line.price_cents, source.qty, source.amount);
  DocumentRepository::write_move(conn, definition.doc_type, doc_id, line_id, warehouse_id,
                                 line.item_id, biz_time, -line.qty, -cost);
  // 入库腿使用独立 biz_type：同一明细行有两条流水，唯一索引按 (doc_line_id, biz_type) 约束。
  DocumentRepository::write_move(conn, definition.doc_type + "_IN", doc_id, line_id,
                                 target_warehouse_id, line.item_id, biz_time, line.qty, cost);
}

// 盘点：明细数量为实盘数，按差额写调整流水；差额为 0 不写。
void apply_stocktake(Conn& conn, const DocumentDefinition& definition, std::int64_t doc_id,
                     std::int64_t line_id, std::int64_t warehouse_id, const std::string& biz_time,
                     const DocLineInput& line) {
  const BalanceState balance = DocumentRepository::read_balance(conn, warehouse_id, line.item_id);
  const std::int64_t diff = line.qty - balance.qty;
  if (diff == 0) {
    return;
  }
  std::int64_t amount = 0;
  if (diff > 0) {
    amount = balance.qty > 0 ? moving_average_cost(diff, line.price_cents, balance.qty,
                                                   balance.amount)
                             : mul_qty_price(diff, line.price_cents);
  } else {
    amount = -moving_average_cost(-diff, line.price_cents, balance.qty, balance.amount);
  }
  DocumentRepository::write_move(conn, definition.doc_type + (diff > 0 ? "_IN" : "_OUT"),
                                 doc_id, line_id, warehouse_id, line.item_id, biz_time, diff,
                                 amount);
}

// 成本调整：数量不变，只改结存金额；零库存不允许留下金额，调整后金额不能为负。
void apply_cost_adjust(Conn& conn, const DocumentDefinition& definition, std::int64_t doc_id,
                       std::int64_t line_id, const std::string& biz_time,
                       const DocLineInput& line) {
  ensure_warehouse(conn, line.warehouse_id);
  const BalanceState balance =
      DocumentRepository::read_balance(conn, line.warehouse_id, line.item_id);
  const std::int64_t next_amount = balance.amount + line.adjust_cents;
  if (balance.qty == 0 && next_amount != 0) {
    throw AppError("INVALID_INPUT", "零库存不能有结存金额，请用盘点单处理");
  }
  if (next_amount < 0) {
    throw AppError("INVALID_INPUT", "调整后结存金额不能为负");
  }
  DocumentRepository::write_move(conn, definition.doc_type, doc_id, line_id, line.warehouse_id,
                                 line.item_id, biz_time, 0, line.adjust_cents);
}

void apply_stock_move(Conn& conn, const DocumentDefinition& definition, std::int64_t doc_id,
                      std::int64_t line_id, std::int64_t warehouse_id,
                      std::int64_t target_warehouse_id, const std::string& biz_time,
                      const DocLineInput& line) {
  switch (definition.stock_mode) {
    case StockMode::In:
    case StockMode::Out:
      apply_in_or_out(conn, definition, doc_id, line_id, warehouse_id, biz_time, line);
      break;
    case StockMode::Transfer:
      apply_transfer(conn, definition, doc_id, line_id, warehouse_id, target_warehouse_id, biz_time,
                     line);
      break;
    case StockMode::Stocktake:
      apply_stocktake(conn, definition, doc_id, line_id, warehouse_id, biz_time, line);
      break;
    case StockMode::CostAdjust:
      apply_cost_adjust(conn, definition, doc_id, line_id, biz_time, line);
      break;
    case StockMode::None:
      break;
  }
}

void apply_stock_moves(Conn& conn, const DocumentDefinition& definition, std::int64_t doc_id,
                       std::int64_t warehouse_id, std::int64_t target_warehouse_id,
                       const std::string& biz_time, const std::vector<DocLineInput>& lines,
                       const std::vector<std::int64_t>& line_ids) {
  for (std::size_t i = 0; i < lines.size(); ++i) {
    apply_stock_move(conn, definition, doc_id, line_ids.at(i), warehouse_id, target_warehouse_id,
                     biz_time, lines.at(i));
  }
}

// 审核时生成往来台账：销售应收、采购应付，退货为负数（红字）。
void create_ar_ap_entry(Conn& conn, const DocumentDefinition& definition,
                        const DocInput& input, const ValidatedDoc& validated,
                        std::int64_t doc_id, const std::string& doc_no) {
  if (definition.finance_direction == 0) {
    return;
  }
  DocumentRepository::insert_ar_ap_entry(conn, definition, input, validated, doc_id, doc_no);
}

// 反审核：已核销必须拦截；未核销则作废台账，不物理删除。
void void_ar_ap_entry(Conn& conn, std::int64_t doc_id) {
  std::int64_t entry_id = 0;
  std::int64_t settled = 0;
  if (!DocumentRepository::find_open_ar_ap_entry(conn, doc_id, entry_id, settled)) {
    return;
  }
  if (settled != 0) {
    throw AppError("ENTRY_SETTLED", "该单据已有核销记录，请先撤销核销再反审核");
  }
  DocumentRepository::mark_ar_ap_voided(conn, entry_id);
}

// 反审核销售出库单时，把来源订单行的已转数量退回去；订单状态按剩余量重算。
void release_order_conversions(Conn& conn, std::int64_t doc_id) {
  const std::vector<OrderLineLink> links = DocumentRepository::load_order_links(conn, doc_id);
  std::vector<std::int64_t> order_ids;
  for (const OrderLineLink& link : links) {
    DocumentRepository::decrease_converted_qty(conn, link.order_line_id, link.qty);
    std::int64_t order_id = 0;
    if (DocumentRepository::line_owner_doc_id(conn, link.order_line_id, order_id)) {
      if (std::find(order_ids.begin(), order_ids.end(), order_id) == order_ids.end()) {
        order_ids.push_back(order_id);
      }
    }
  }
  for (const std::int64_t order_id : order_ids) {
    std::string order_status;
    if (!DocumentRepository::find_order_status(conn, order_id, order_status)) continue;
    // 已关闭的订单保持关闭，只允许释放数量，不自动恢复可转状态。
    if (order_status == "CLOSED") continue;
    const std::int64_t remaining = DocumentRepository::count_unconverted_lines(conn, order_id);
    DocumentRepository::update_order_status(conn, order_id,
                                            remaining == 0 ? "CONVERTED" : "CONFIRMED");
  }
}

}  // namespace
}  // namespace document_internal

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
    if (DocumentRepository::find_doc_by_request(conn, input.request_id, created.id, created.doc_no,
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
    DocumentRepository::insert_header(
        conn, created.id, created.doc_no, definition->doc_type, definition->partner_kind, input,
        header_warehouse_id(*definition, input), validated, true,
        definition->role == DocumentRole::Order ? "CONFIRMED" : "");
    DocumentRepository::bump_header_version(conn, created.id);
    created.version = 1;
    // 明细税额在落库时解析；用可变副本承载净额，审核时按成本口径直接取用。
    std::vector<DocLineInput> lines = input.lines;
    const std::vector<std::int64_t> line_ids = DocumentRepository::insert_lines(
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
    DocumentRepository::read_approve_header(conn, doc_id, header);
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
        DocumentRepository::load_lines_for_approve(conn, doc_id, input.lines);

    const ValidatedDoc validated = validate_document(conn, input, *definition, true, true);
    enforce_credit_limit(conn, *definition, input, validated, doc_id, confirm_credit,
                         credit_limit_mode_);
    if (definition->affects_stock) {
      apply_stock_moves(conn, *definition, doc_id, input.warehouse_id,
                        input.target_warehouse_id, validated.biz_time, input.lines, line_ids);
    }
    const AuditStamp stamp = audit_stamp();
    DocumentRepository::approve_header(conn, doc_id, validated, stamp.at, stamp.by,
                                       expected_version);
    if (definition->role == DocumentRole::Order) {
      DocumentRepository::confirm_order(conn, doc_id);
    }
    if (definition->on_approve) {
      definition->on_approve(conn, doc_id);
    }
    create_ar_ap_entry(conn, *definition, input, validated, doc_id, header.doc_no);
    audit_write(conn, "approve", "document", doc_id, header.doc_no,
                doc_detail(definition->doc_type, validated));
  });
}

void DocumentEngine::reverse(std::int64_t doc_id, std::int64_t expected_version) {
  db_.write_durable([&](Conn& conn) {
    DocHeaderState header;
    DocumentRepository::read_reverse_header(conn, doc_id, header);
    const std::string& doc_type = header.doc_type;
    ensure_doc_version(doc_id, header.version, expected_version, "reverse");
    if (header.status != "APPROVED") {
      throw AppError("INVALID_STATUS", "只有已审核的单据可以反审核");
    }
    const DocumentDefinition* reversed_definition = find_document_definition(doc_type);
    if (reversed_definition != nullptr && reversed_definition->role == DocumentRole::Order) {
      throw AppError("INVALID_STATUS", "订单不支持反审核，请使用关闭");
    }
    void_ar_ap_entry(conn, doc_id);

    const std::vector<LedgerRow> rows =
        DocumentRepository::load_ledger_rows(conn, doc_id, doc_type);

    if (doc_type == "CST_ADJ") {
      // 反审核会把调整金额反向扣除；若后续业务已把这份金额结转出去，
      // 直接回退会让结存金额变负，必须拒绝并提示先处理后续业务。
      std::map<std::pair<std::int64_t, std::int64_t>, std::int64_t> required;
      for (const LedgerRow& row : rows) {
        if (row.amount > 0) {
          required[{row.warehouse_id, row.item_id}] += row.amount;
        }
      }
      for (const auto& [key, amount] : required) {
        const BalanceState balance = DocumentRepository::read_balance(conn, key.first, key.second);
        if (balance.amount - amount < 0) {
          throw AppError("REVERSE_WOULD_NEGATIVE",
                         "反审核会使结存金额为负，请先处理后续出库或成本调整");
        }
      }
    }

    // 入库类单据（采购入库、销售退货、其他入库、调拨入库腿、盘盈）反审核会扣回库存。
    // 如果这批货已被后续出库消耗，直接回退会把结存扣成负数，必须在写流水前拒绝。
    {
      std::map<std::pair<std::int64_t, std::int64_t>, std::int64_t> inbound;
      for (const LedgerRow& row : rows) {
        if (row.qty > 0) inbound[{row.warehouse_id, row.item_id}] += row.qty;
      }
      for (const auto& [key, qty] : inbound) {
        const BalanceState balance = DocumentRepository::read_balance(conn, key.first, key.second);
        if (balance.qty - qty < 0) {
          std::string code;
          std::string name;
          DocumentRepository::item_code_name(conn, key.second, code, name);
          throw AppError("REVERSE_WOULD_NEGATIVE",
                         "反审核会使结存数量为负：" + code + " " + name + " 当前结存 " +
                             qty_text(balance.qty) + "，需撤回 " + qty_text(qty) +
                             "；请先处理后续出库");
        }
      }
    }

    for (const LedgerRow& row : rows) {
      // 单腿单据沿用 REVERSE；调拨的入库腿追加独立类型，避免同一明细行的唯一索引冲突。
      const std::string reverse_type =
          row.biz_type == doc_type ? "REVERSE" : row.biz_type + "_REVERSE";
      DocumentRepository::insert_reverse_ledger(conn, doc_id, row, reverse_type);
      DocumentRepository::apply_balance_delta(conn, row.warehouse_id, row.item_id, -row.qty,
                                              -row.amount);
    }

    DocumentRepository::void_header(conn, doc_id, expected_version);
    release_order_conversions(conn, doc_id);

    if (const DocumentDefinition* definition = find_document_definition(doc_type)) {
      if (definition->on_reverse) {
        definition->on_reverse(conn, doc_id);
      }
    }
    audit_write(conn, "reverse", "document", doc_id, header.doc_no);
  });
}

OrderConversion DocumentEngine::convert_order(std::int64_t order_id,
                                              const OrderConvertInput& input) {
  if (input.lines.empty()) {
    throw AppError("INVALID_INPUT", "请选择要下推的订单行");
  }

  OrderConversion result;
  db_.write([&](Conn& conn) {
    // 幂等：同一个 request_id 只生成一张下游单据，重复提交直接返回首次创建的那张。
    // 必须放在 enforce_document_quota 之前，避免回放时误扣配额。
    std::int64_t replay_version = 0;
    if (DocumentRepository::find_doc_by_request(conn, input.request_id, result.doc_id,
                                                result.doc_no, replay_version)) {
      DocumentRepository::find_order_status(conn, order_id, result.order_status);
      return;
    }
    if (input.request_id.empty()) {
      log_warn("下推未带 request_id（无幂等键）: order_id=" + std::to_string(order_id));
    }
    enforce_document_quota(conn);
    OrderHeaderState order;
    DocumentRepository::read_order_header(conn, order_id, order);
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

    const std::vector<OrderLineRow> order_lines = DocumentRepository::load_order_lines(conn, order_id);

    const DocumentDefinition* downstream_definition =
        find_document_definition(order_definition->order_converts_to);
    if (downstream_definition == nullptr) {
      throw AppError("UNKNOWN_DOC_TYPE",
                     "下推目标单据定义缺失: " + order_definition->order_converts_to);
    }

    DocInput downstream;
    downstream.doc_type = downstream_definition->doc_type;
    downstream.warehouse_id = input.warehouse_id > 0 ? input.warehouse_id : order.warehouse_id;
    downstream.doc_date = input.doc_date;
    // 销售订单的往来方在 customer_id，采购订单在 partner_id；`customer` 列统一存名称快照。
    downstream.partner_id = order_definition->partner_kind == PartnerKind::Customer
                                ? order.customer_id
                                : order.partner_id;
    downstream.partner = order.customer;
    // 下推出的销售出库沿用订单上的业务员，避免业绩归属丢失。
    downstream.salesperson_id = order.salesperson_id;
    // 备注只做一次快照复制：不拼来源单号，后续订单再改不影响已生成单据。
    // 目标单仍是普通单据，备注走同一套 200 字符校验。
    downstream.remark = order.remark;
    // 幂等键随下游单据头落库，重放时由 find_doc_by_request 命中。
    downstream.request_id = input.request_id;

    std::vector<std::pair<std::int64_t, std::int64_t>> allocations;
    std::int64_t converted_total = 0;
    for (const OrderConvertLine& allocation : input.lines) {
      const auto found = std::find_if(order_lines.begin(), order_lines.end(),
                                      [&](const OrderLineRow& line) {
                                        return line.id == allocation.order_line_id;
                                      });
      if (found == order_lines.end()) {
        throw AppError("INVALID_INPUT", "订单行不存在：" +
                                            std::to_string(allocation.order_line_id));
      }
      if (allocation.qty <= 0) {
        throw AppError("INVALID_INPUT", "下推数量必须大于 0");
      }
      if (std::find_if(allocations.begin(), allocations.end(),
                       [&](const auto& item) {
                         return item.first == allocation.order_line_id;
                       }) != allocations.end()) {
        throw AppError("INVALID_INPUT", "同一订单行不能重复提交");
      }
      if (found->converted_qty + allocation.qty > found->qty) {
        throw AppError("ORDER_QTY_EXCEEDED",
                       "下推数量超过订单剩余数量：" + qty_text(allocation.qty) + " > " +
                           qty_text(found->qty - found->converted_qty));
      }
      downstream.lines.push_back(DocLineInput{
          .item_id = found->item_id,
          .qty = allocation.qty,
          .price_cents =
              allocation.price_cents >= 0 ? allocation.price_cents : found->price_cents,
          .source_order_line_id = found->id});
      allocations.emplace_back(allocation.order_line_id, allocation.qty);
      converted_total += allocation.qty;
    }

    const ValidatedDoc validated =
        validate_document(conn, downstream, *downstream_definition, true, true);
    result.doc_id = next_id();
    // 下推直接生成已审核出库单并挂应收，信用额度必须与手工审核同口径卡住。
    enforce_credit_limit(conn, *downstream_definition, downstream, validated, result.doc_id,
                         input.confirm_credit, credit_limit_mode_);
    result.doc_no =
        allocate_doc_no(conn, downstream_definition->doc_no_prefix, validated.doc_date);
    DocumentRepository::insert_header(
        conn, result.doc_id, result.doc_no, downstream_definition->doc_type,
        downstream_definition->partner_kind, downstream,
        header_warehouse_id(*downstream_definition, downstream), validated, true, "");
    const std::vector<std::int64_t> line_ids =
        DocumentRepository::insert_lines(conn, result.doc_id, downstream.lines, false);
    apply_stock_moves(conn, *downstream_definition, result.doc_id, downstream.warehouse_id,
                      downstream.target_warehouse_id, validated.biz_time, downstream.lines,
                      line_ids);
    create_ar_ap_entry(conn, *downstream_definition, downstream, validated, result.doc_id,
                       result.doc_no);

    for (const auto& allocation : allocations) {
      DocumentRepository::increment_converted_qty(conn, allocation.first, allocation.second);
    }
    const std::int64_t remaining = DocumentRepository::count_unconverted_lines(conn, order_id);
    result.order_status = remaining == 0 ? "CONVERTED" : "CONFIRMED";
    DocumentRepository::update_order_status(conn, order_id, result.order_status);

    audit_write(conn, "convert_order", "document", order_id, order.doc_no,
                "{\"out_doc_id\":" + std::to_string(result.doc_id) + ",\"out_doc_no\":\"" +
                    result.doc_no + "\",\"qty\":\"" + qty_text(converted_total) + "\"}");
  });
  return result;
}

void DocumentEngine::close_order(std::int64_t order_id) {
  db_.write([&](Conn& conn) {
    OrderHeaderState order;
    DocumentRepository::read_close_order_header(conn, order_id, order);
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
    DocumentRepository::close_order_status(conn, order_id);
    audit_write(conn, "close_order", "document", order_id, order.doc_no);
  });
}

}  // namespace xiaotu
