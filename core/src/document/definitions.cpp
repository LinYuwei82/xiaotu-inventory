// 单据类型定义：按交易、库存、订单和其他出入库分组，顺序与历史定义表一致。

#include "xiaotu/document.h"

#include <cstdint>
#include <vector>

#include "xiaotu/qty.h"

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

void append_trade_definitions(std::vector<DocumentDefinition>& definitions) {
  // 销售出库：保存即审核，出库方向，成本走移动加权平均，取价方式为手工录入。
  definitions.push_back(DocumentDefinition{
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
  });
  // 采购入库的定义先落位（M1 接入，不改流程代码）。
  definitions.push_back(DocumentDefinition{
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
  });
  // 采购退货：出库方向，按录入退货单价冲减库存金额（供应商退款口径）。
  definitions.push_back(DocumentDefinition{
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
  });
  // 销售退货：入库方向。本版未做「退货关联原销售单」，成本按退货时的移动
  // 加权成本冲回（与出库同一套成本口径），不使用单据上的销售单价。
  definitions.push_back(DocumentDefinition{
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
  });
}

void append_stock_definitions(std::vector<DocumentDefinition>& definitions) {
  // 调拨：源仓按移动加权平均出库，目标仓按同一成本入库。
  definitions.push_back(DocumentDefinition{
      .doc_type = "STK_TRF",
      .doc_no_prefix = "DBD",
      .stock_mode = StockMode::Transfer,
      .affects_stock = true,
      .price_source = PriceSource::Manual,
      .cost_hook = nullptr,
      .on_approve = nullptr,
      .on_reverse = nullptr,
  });
  // 盘点：明细数量为实盘数，审核时按差额生成调整流水。
  definitions.push_back(DocumentDefinition{
      .doc_type = "STK_CNT",
      .doc_no_prefix = "PDD",
      .stock_mode = StockMode::Stocktake,
      .affects_stock = true,
      .price_source = PriceSource::Manual,
      .cost_hook = nullptr,
      .on_approve = nullptr,
      .on_reverse = nullptr,
  });
  // 成本调整：不改数量，只按明细行仓库调整结存金额；审核权限仅 cost.adjust。
  definitions.push_back(DocumentDefinition{
      .doc_type = "CST_ADJ",
      .doc_no_prefix = "CBTZ",
      .stock_mode = StockMode::CostAdjust,
      .affects_stock = true,
      .price_source = PriceSource::Manual,
      .cost_hook = nullptr,
      .on_approve = nullptr,
      .on_reverse = nullptr,
      .write_permission = "cost.adjust",
  });
}

void append_order_definitions(std::vector<DocumentDefinition>& definitions) {
  // 销售订单：只做需求确认与转出库来源，不占库存、不写流水、不产生往来。
  definitions.push_back(DocumentDefinition{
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
  });
  // 采购订单：只做需求确认与转入库来源，不占库存、不写流水、不产生往来。
  definitions.push_back(DocumentDefinition{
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
  });
}

void append_other_definitions(std::vector<DocumentDefinition>& definitions) {
  // 其他入库：按录入单价增加库存金额，不绑定往来单位、不产生应收应付。
  definitions.push_back(DocumentDefinition{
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
  });
  // 其他出库：按当前移动加权平均结转成本，出库前校验可用库存，不产生往来。
  definitions.push_back(DocumentDefinition{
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
  });
}

} // namespace

const std::vector<DocumentDefinition>& document_definitions() {
  static const std::vector<DocumentDefinition> definitions = [] {
    std::vector<DocumentDefinition> result;
    result.reserve(11);
    append_trade_definitions(result);
    append_stock_definitions(result);
    append_order_definitions(result);
    append_other_definitions(result);
    return result;
  }();
  return definitions;
}

} // namespace xiaotu
