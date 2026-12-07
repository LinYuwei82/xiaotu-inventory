#include "print_internal.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace xiaotu::print_internal {

PrintColumnDef column_def(std::string key, std::string label, std::string type, std::string align,
                          int width_mm) {
  return PrintColumnDef{.key = std::move(key),
                        .label = std::move(label),
                        .type = std::move(type),
                        .align = std::move(align),
                        .width_mm = width_mm};
}

} // namespace xiaotu::print_internal

namespace xiaotu {
namespace {

using print_internal::column_def;

std::vector<PrintColumnDef> document_columns() {
  // 九种单据的明细列一致，模板只决定显示哪些、顺序与宽度。
  return {
      column_def("line_no", "序号", "INTEGER", "LEFT", 10),
      column_def("item_code", "商品编码", "TEXT", "LEFT", 26),
      column_def("item_name", "商品名称", "TEXT", "LEFT", 40),
      column_def("spec", "规格", "TEXT", "LEFT", 22),
      column_def("unit", "单位", "TEXT", "CENTER", 10),
      column_def("qty", "数量", "INTEGER", "RIGHT", 14),
      column_def("price_cents", "单价（元）", "MONEY", "RIGHT", 18),
      column_def("amount_cents", "金额（录入价）", "MONEY", "RIGHT", 20),
      column_def("tax_rate_text", "税率", "TEXT", "CENTER", 12),
      column_def("tax_cents", "税额（元）", "MONEY", "RIGHT", 18),
      column_def("with_tax_cents", "价税合计（元）", "MONEY", "RIGHT", 20),
  };
}

std::vector<PrintColumnDef> balance_columns() {
  return {
      column_def("item_code", "商品编码", "TEXT", "LEFT", 26),
      column_def("item_name", "商品名称", "TEXT", "LEFT", 44),
      column_def("unit", "单位", "TEXT", "CENTER", 12),
      column_def("warehouse_code", "仓库编码", "TEXT", "LEFT", 22),
      column_def("warehouse_name", "仓库名称", "TEXT", "LEFT", 28),
      column_def("qty", "数量", "INTEGER", "RIGHT", 14),
      column_def("amount_cents", "金额（元）", "MONEY", "RIGHT", 22),
  };
}

std::vector<PrintColumnDef> ledger_columns() {
  return {
      column_def("biz_time", "时间", "TEXT", "LEFT", 22),
      column_def("biz_type", "类型", "TEXT", "CENTER", 22),
      column_def("biz_category", "业务类型", "TEXT", "CENTER", 12),
      column_def("doc_no", "单据号", "TEXT", "LEFT", 26),
      column_def("item_code", "商品编码", "TEXT", "LEFT", 22),
      column_def("item_name", "商品名称", "TEXT", "LEFT", 30),
      column_def("warehouse_name", "仓库", "TEXT", "LEFT", 20),
      column_def("qty", "数量", "INTEGER", "RIGHT", 12),
      column_def("amount_cents", "金额（元）", "MONEY", "RIGHT", 18),
  };
}

std::vector<PrintColumnDef> flow_columns() {
  return {
      column_def("item_code", "商品编码", "TEXT", "LEFT", 20),
      column_def("item_name", "商品名称", "TEXT", "LEFT", 30),
      column_def("unit", "单位", "TEXT", "CENTER", 10),
      column_def("warehouse_code", "仓库编码", "TEXT", "LEFT", 20),
      column_def("warehouse_name", "仓库名称", "TEXT", "LEFT", 20),
      column_def("opening_qty", "期初数量", "INTEGER", "RIGHT", 12),
      column_def("in_qty", "收入数量", "INTEGER", "RIGHT", 12),
      column_def("out_qty", "发出数量", "INTEGER", "RIGHT", 12),
      column_def("closing_qty", "期末数量", "INTEGER", "RIGHT", 12),
      column_def("in_amount_cents", "收入金额（元）", "MONEY", "RIGHT", 18),
      column_def("out_amount_cents", "发出金额（元）", "MONEY", "RIGHT", 18),
      column_def("adjust_amount_cents", "其他调整（元）", "MONEY", "RIGHT", 16),
  };
}

std::vector<PrintColumnDef> summary_columns() {
  return {
      column_def("item_code", "商品编码", "TEXT", "LEFT", 24),
      column_def("item_name", "商品名称", "TEXT", "LEFT", 28),
      column_def("unit", "单位", "TEXT", "CENTER", 10),
      column_def("opening_qty", "期初数量", "INTEGER", "RIGHT", 12),
      column_def("opening_amount_cents", "期初金额（元）", "MONEY", "RIGHT", 15),
      column_def("in_qty", "入库数量", "INTEGER", "RIGHT", 12),
      column_def("in_amount_cents", "入库金额（元）", "MONEY", "RIGHT", 15),
      column_def("out_qty", "出库数量", "INTEGER", "RIGHT", 12),
      column_def("out_amount_cents", "出库金额（元）", "MONEY", "RIGHT", 15),
      column_def("adjust_amount_cents", "其他调整（元）", "MONEY", "RIGHT", 14),
      column_def("closing_qty", "期末数量", "INTEGER", "RIGHT", 12),
      column_def("closing_amount_cents", "期末金额（元）", "MONEY", "RIGHT", 15),
  };
}

std::vector<PrintColumnDef> profit_columns() {
  return {
      column_def("item_code", "商品编码", "TEXT", "LEFT", 24),
      column_def("item_name", "商品名称", "TEXT", "LEFT", 38),
      column_def("unit", "单位", "TEXT", "CENTER", 10),
      column_def("qty", "销售数量", "INTEGER", "RIGHT", 12),
      column_def("revenue_cents", "销售收入（元）", "MONEY", "RIGHT", 18),
      column_def("cost_cents", "销售成本（元）", "MONEY", "RIGHT", 18),
      column_def("profit_cents", "毛利（元）", "MONEY", "RIGHT", 18),
      column_def("margin", "毛利率", "PERCENT", "RIGHT", 12),
  };
}

std::vector<PrintColumnDef> aging_columns() {
  return {
      column_def("partner_name", "往来单位", "TEXT", "LEFT", 36),
      column_def("direction", "方向", "TEXT", "CENTER", 12),
      column_def("total_cents", "合计（元）", "MONEY", "RIGHT", 18),
      column_def("not_due_cents", "未到期（元）", "MONEY", "RIGHT", 18),
      column_def("d1_30_cents", "1-30 天（元）", "MONEY", "RIGHT", 18),
      column_def("d31_60_cents", "31-60 天（元）", "MONEY", "RIGHT", 18),
      column_def("d61_90_cents", "61-90 天（元）", "MONEY", "RIGHT", 18),
      column_def("d90_plus_cents", "90 天以上（元）", "MONEY", "RIGHT", 18),
  };
}

std::vector<PrintColumnDef> statement_columns() {
  return {
      column_def("date", "日期", "TEXT", "LEFT", 22),
      column_def("kind", "类型", "TEXT", "CENTER", 14),
      column_def("doc_no", "单号", "TEXT", "LEFT", 30),
      column_def("summary", "摘要", "TEXT", "LEFT", 42),
      column_def("increase_cents", "增加（元）", "MONEY", "RIGHT", 18),
      column_def("decrease_cents", "减少（元）", "MONEY", "RIGHT", 18),
      column_def("balance_cents", "余额（元）", "MONEY", "RIGHT", 18),
  };
}

std::vector<PrintColumnDef> fund_ledger_columns() {
  return {
      column_def("date", "日期", "TEXT", "LEFT", 22),
      column_def("kind", "类型", "TEXT", "CENTER", 12),
      column_def("doc_no", "单号", "TEXT", "LEFT", 30),
      column_def("partner_name", "往来单位", "TEXT", "LEFT", 30),
      column_def("method", "结算方式", "TEXT", "CENTER", 14),
      column_def("operator", "经办人", "TEXT", "LEFT", 16),
      column_def("summary", "摘要", "TEXT", "LEFT", 36),
      column_def("income_cents", "收入（元）", "MONEY", "RIGHT", 18),
      column_def("expense_cents", "支出（元）", "MONEY", "RIGHT", 18),
      column_def("balance_cents", "余额（元）", "MONEY", "RIGHT", 18),
  };
}

} // namespace

const std::vector<PrintTargetDef>& print_targets() {
  static const std::vector<PrintTargetDef> targets = [] {
    const auto docs = document_columns();
    const auto balance = balance_columns();
    const auto ledger = ledger_columns();
    const auto flow = flow_columns();
    const auto summary = summary_columns();
    const auto profit = profit_columns();
    const auto aging = aging_columns();
    const auto statement = statement_columns();
    const auto fund = fund_ledger_columns();

    const auto purchase_detail = print_internal::purchase_detail_columns();
    const auto purchase_supplier = print_internal::purchase_supplier_columns();
    const auto purchase_item = print_internal::purchase_item_columns();
    const auto other_flow = print_internal::other_flow_columns();
    const auto cost_adjust = print_internal::cost_adjust_columns();
    const auto sales_customer = print_internal::sales_customer_columns();
    const auto sales_salesperson = print_internal::sales_salesperson_columns();

    return std::vector<PrintTargetDef>{
        {"DOC", "SAL_OUT", "销售出库单", docs},
        {"DOC", "PUR_IN", "采购入库单", docs},
        {"DOC", "PUR_RET", "采购退货单", docs},
        {"DOC", "SAL_RET", "销售退货单", docs},
        {"DOC", "STK_TRF", "库存调拨单", docs},
        {"DOC", "STK_CNT", "库存盘点单", docs},
        {"DOC", "OTH_IN", "其他入库单", docs},
        {"DOC", "OTH_OUT", "其他出库单", docs},
        {"DOC", "SAL_ORDER", "销售订单", docs},
        {"DOC", "PUR_ORDER", "采购订单", docs},
        {"DOC", "CST_ADJ", "成本调整单", cost_adjust},
        {"REPORT", "stock-balance", "库存余额表", balance},
        {"REPORT", "stock-ledger", "库存流水明细", ledger},
        {"REPORT", "goods-flow", "收发明细", flow},
        {"REPORT", "inventory-summary", "进销存汇总", summary},
        {"REPORT", "sales-profit", "销售毛利", profit},
        {"REPORT", "sales-customer", "销售报表（按客户）", sales_customer},
        {"REPORT", "sales-salesperson", "销售报表（按业务员）", sales_salesperson},
        {"REPORT", "purchase-detail", "采购明细", purchase_detail},
        {"REPORT", "purchase-summary-supplier", "采购汇总（按供应商）", purchase_supplier},
        {"REPORT", "purchase-summary-item", "采购汇总（按商品）", purchase_item},
        {"REPORT", "other-flow-summary", "其他出入库汇总", other_flow},
        {"REPORT", "ar-ap-aging", "应收应付余额与账龄", aging},
        {"REPORT", "statement", "对账单", statement},
        {"REPORT", "fund-ledger", "资金流水", fund},
    };
  }();
  return targets;
}

const PrintTargetDef* find_print_target(std::string_view target_type, std::string_view target_key) {
  for (const PrintTargetDef& target : print_targets()) {
    if (target.type == target_type && target.key == target_key)
      return &target;
  }
  return nullptr;
}

const PrintColumnDef* find_print_column(const PrintTargetDef& target, std::string_view column_key) {
  for (const PrintColumnDef& column : target.columns) {
    if (column.key == column_key)
      return &column;
  }
  return nullptr;
}

} // namespace xiaotu
