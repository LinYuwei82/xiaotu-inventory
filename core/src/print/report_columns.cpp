#include "print_internal.h"

#include <vector>

namespace xiaotu::print_internal {

std::vector<PrintColumnDef> purchase_detail_columns() {
  return {
      column_def("date", "日期", "TEXT", "LEFT", 22),
      column_def("doc_no", "单号", "TEXT", "LEFT", 28),
      column_def("kind", "类型", "TEXT", "CENTER", 14),
      column_def("supplier", "供应商", "TEXT", "LEFT", 30),
      column_def("item_code", "商品编码", "TEXT", "LEFT", 24),
      column_def("item_name", "商品名称", "TEXT", "LEFT", 34),
      column_def("spec", "规格", "TEXT", "LEFT", 20),
      column_def("unit", "单位", "TEXT", "CENTER", 10),
      column_def("warehouse_name", "仓库", "TEXT", "LEFT", 22),
      column_def("qty", "数量", "INTEGER", "RIGHT", 14),
      column_def("price_cents", "单价（元）", "MONEY", "RIGHT", 16),
      column_def("amount_cents", "金额（元）", "MONEY", "RIGHT", 18),
  };
}

std::vector<PrintColumnDef> purchase_supplier_columns() {
  // 采购汇总：入库与退货分列，均价只取入库行（无入库时打印「—」）。
  return {
      column_def("supplier", "供应商", "TEXT", "LEFT", 40),
      column_def("in_qty", "入库数量", "INTEGER", "RIGHT", 16),
      column_def("in_amount_cents", "入库金额（元）", "MONEY", "RIGHT", 20),
      column_def("return_amount_cents", "退货额（元）", "MONEY", "RIGHT", 20),
      column_def("qty", "净数量", "INTEGER", "RIGHT", 16),
      column_def("amount_cents", "净金额（元）", "MONEY", "RIGHT", 20),
      column_def("avg_price_cents", "入库均价（元）", "MONEY", "RIGHT", 20),
  };
}

std::vector<PrintColumnDef> purchase_item_columns() {
  return {
      column_def("item_code", "商品编码", "TEXT", "LEFT", 20),
      column_def("item_name", "商品名称", "TEXT", "LEFT", 34),
      column_def("spec", "规格", "TEXT", "LEFT", 18),
      column_def("unit", "单位", "TEXT", "CENTER", 10),
      column_def("in_qty", "入库数量", "INTEGER", "RIGHT", 14),
      column_def("in_amount_cents", "入库金额（元）", "MONEY", "RIGHT", 18),
      column_def("return_amount_cents", "退货额（元）", "MONEY", "RIGHT", 18),
      column_def("qty", "净数量", "INTEGER", "RIGHT", 14),
      column_def("amount_cents", "净金额（元）", "MONEY", "RIGHT", 18),
      column_def("avg_price_cents", "入库均价（元）", "MONEY", "RIGHT", 18),
  };
}

std::vector<PrintColumnDef> other_flow_columns() {
  return {
      column_def("category", "业务类型", "TEXT", "LEFT", 36),
      column_def("in_qty", "入库数量", "INTEGER", "RIGHT", 34),
      column_def("in_amount_cents", "入库金额（元）", "MONEY", "RIGHT", 36),
      column_def("out_qty", "出库数量", "INTEGER", "RIGHT", 34),
      column_def("out_amount_cents", "出库金额（元）", "MONEY", "RIGHT", 36),
  };
}

std::vector<PrintColumnDef> cost_adjust_columns() {
  return {
      column_def("item_code", "商品编码", "TEXT", "LEFT", 24),
      column_def("item_name", "商品", "TEXT", "LEFT", 36),
      column_def("spec", "规格", "TEXT", "LEFT", 22),
      column_def("unit", "单位", "TEXT", "CENTER", 12),
      column_def("warehouse", "仓库", "TEXT", "LEFT", 22),
      column_def("adjust_cents", "调整金额（元）", "MONEY", "RIGHT", 20),
      column_def("adjust_reason", "调整原因", "TEXT", "LEFT", 44),
  };
}

std::vector<PrintColumnDef> sales_customer_columns() {
  return {
      column_def("name", "客户", "TEXT", "LEFT", 40),
      column_def("orders", "单数", "INTEGER", "RIGHT", 12),
      column_def("qty", "销售数量", "INTEGER", "RIGHT", 16),
      column_def("sales_cents", "销售额（元）", "MONEY", "RIGHT", 20),
      column_def("return_cents", "退货额（元）", "MONEY", "RIGHT", 20),
      column_def("net_cents", "净销售额（元）", "MONEY", "RIGHT", 20),
      column_def("cost_cents", "成本（元）", "MONEY", "RIGHT", 18),
      column_def("profit_cents", "毛利（元）", "MONEY", "RIGHT", 18),
      column_def("margin", "毛利率", "TEXT", "RIGHT", 14),
      column_def("ratio", "销售额占比", "TEXT", "RIGHT", 16),
  };
}

std::vector<PrintColumnDef> sales_salesperson_columns() {
  return {
      column_def("name", "业务员", "TEXT", "LEFT", 32),
      column_def("orders", "单数", "INTEGER", "RIGHT", 12),
      column_def("customers", "客户数", "INTEGER", "RIGHT", 14),
      column_def("qty", "销售数量", "INTEGER", "RIGHT", 16),
      column_def("sales_cents", "销售额（元）", "MONEY", "RIGHT", 20),
      column_def("return_cents", "退货额（元）", "MONEY", "RIGHT", 20),
      column_def("net_cents", "净销售额（元）", "MONEY", "RIGHT", 20),
      column_def("cost_cents", "成本（元）", "MONEY", "RIGHT", 18),
      column_def("profit_cents", "毛利（元）", "MONEY", "RIGHT", 18),
      column_def("margin", "毛利率", "TEXT", "RIGHT", 14),
      column_def("ratio", "销售额占比", "TEXT", "RIGHT", 16),
  };
}

} // namespace xiaotu::print_internal
