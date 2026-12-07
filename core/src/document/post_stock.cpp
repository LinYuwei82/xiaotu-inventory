// 审核库存过账：出入库、调拨、盘点与成本调整。成本算法和写入顺序保持不变。

#include "post_internal.h"

#include "inventory_store.h"
#include "settings_store.h"

#include <cstdint>
#include <string>
#include <vector>

#include "xiaotu/error.h"
#include "xiaotu/qty.h"

namespace xiaotu::document_internal {
namespace {

// 负库存开关：按 app_setting 的显式 '1' 放行；任何其他值都按拒绝处理。
void apply_in_or_out(Conn& conn, const DocumentDefinition& definition, std::int64_t doc_id,
                     std::int64_t line_id, std::int64_t warehouse_id, const std::string& biz_time,
                     const DocLineInput& line) {
  const BalanceState balance = inventory_store::read_balance(conn, warehouse_id, line.item_id);
  const bool outgoing = definition.stock_mode == StockMode::Out;
  if (outgoing && !settings_store::allow_negative_stock(conn)) {
    inventory_store::ensure_available(conn, warehouse_id, line.item_id, line.qty);
  }

  const CostBasis basis = current_cost_basis(conn);
  const std::int64_t cost =
      definition.cost_hook ? definition.cost_hook(line, balance.qty, balance.amount, basis) : 0;
  inventory_store::write_move(conn, definition.doc_type, doc_id, line_id, warehouse_id,
                              line.item_id, biz_time, outgoing ? -line.qty : line.qty,
                              outgoing ? -cost : cost);
}

// 调拨：源仓按移动加权平均出库，目标仓按同一成本入库，两侧同一事务。
void apply_transfer(Conn& conn, const DocumentDefinition& definition, std::int64_t doc_id,
                    std::int64_t line_id, std::int64_t warehouse_id,
                    std::int64_t target_warehouse_id, const std::string& biz_time,
                    const DocLineInput& line) {
  inventory_store::ensure_available(conn, warehouse_id, line.item_id, line.qty);
  const BalanceState source = inventory_store::read_balance(conn, warehouse_id, line.item_id);
  const std::int64_t cost =
      moving_average_cost(line.qty, line.price_cents, source.qty, source.amount);
  inventory_store::write_move(conn, definition.doc_type, doc_id, line_id, warehouse_id,
                              line.item_id, biz_time, -line.qty, -cost);
  // 入库腿使用独立 biz_type：同一明细行有两条流水，唯一索引按 (doc_line_id, biz_type) 约束。
  inventory_store::write_move(conn, definition.doc_type + "_IN", doc_id, line_id,
                              target_warehouse_id, line.item_id, biz_time, line.qty, cost);
}

// 盘点：明细数量为实盘数，按差额写调整流水；差额为 0 不写。
void apply_stocktake(Conn& conn, const DocumentDefinition& definition, std::int64_t doc_id,
                     std::int64_t line_id, std::int64_t warehouse_id, const std::string& biz_time,
                     const DocLineInput& line) {
  const BalanceState balance = inventory_store::read_balance(conn, warehouse_id, line.item_id);
  const std::int64_t diff = line.qty - balance.qty;
  if (diff == 0) {
    return;
  }
  std::int64_t amount = 0;
  if (diff > 0) {
    amount = balance.qty > 0
                 ? moving_average_cost(diff, line.price_cents, balance.qty, balance.amount)
                 : mul_qty_price(diff, line.price_cents);
  } else {
    amount = -moving_average_cost(-diff, line.price_cents, balance.qty, balance.amount);
  }
  inventory_store::write_move(conn, definition.doc_type + (diff > 0 ? "_IN" : "_OUT"), doc_id,
                              line_id, warehouse_id, line.item_id, biz_time, diff, amount);
}

// 成本调整：数量不变，只改结存金额；零库存不允许留下金额，调整后金额不能为负。
void apply_cost_adjust(Conn& conn, const DocumentDefinition& definition, std::int64_t doc_id,
                       std::int64_t line_id, const std::string& biz_time,
                       const DocLineInput& line) {
  ensure_warehouse(conn, line.warehouse_id);
  const BalanceState balance = inventory_store::read_balance(conn, line.warehouse_id, line.item_id);
  const std::int64_t next_amount = balance.amount + line.adjust_cents;
  if (balance.qty == 0 && next_amount != 0) {
    throw AppError("INVALID_INPUT", "零库存不能有结存金额，请用盘点单处理");
  }
  if (next_amount < 0) {
    throw AppError("INVALID_INPUT", "调整后结存金额不能为负");
  }
  inventory_store::write_move(conn, definition.doc_type, doc_id, line_id, line.warehouse_id,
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

} // namespace

void apply_stock_moves(Conn& conn, const DocumentDefinition& definition, std::int64_t doc_id,
                       std::int64_t warehouse_id, std::int64_t target_warehouse_id,
                       const std::string& biz_time, const std::vector<DocLineInput>& lines,
                       const std::vector<std::int64_t>& line_ids) {
  for (std::size_t i = 0; i < lines.size(); ++i) {
    apply_stock_move(conn, definition, doc_id, line_ids.at(i), warehouse_id, target_warehouse_id,
                     biz_time, lines.at(i));
  }
}

} // namespace xiaotu::document_internal
