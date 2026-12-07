#include "api_test_support.h"

namespace xiaotu::test_api {

void check_csv_header(httplib::Client& client, const std::string& path,
                      const std::string& expected) {
  const auto res = client.Get(path);
  check(res && res->status == 200, path + " 导出应返回 200");
  if (res) {
    check(res->body.find(expected) != std::string::npos,
          path + " 的导出表头应与列声明一致");
  }
}

void check_row_keys(const nlohmann::json& row,
                    const std::vector<std::string>& keys,
                    const std::string& label) {
  check(row.is_object() && row.size() == keys.size(),
        label + " 字段数应与列声明一致（实际 " + std::to_string(row.size()) + "）");
  for (const auto& key : keys) {
    check(row.contains(key), label + " 应包含字段 " + key);
  }
}

void check_csv_headers(ApiContext& api) {
  auto& client = *api.client;
  const bool community = api.community;
    // 导出表头：一次性与流式导出都直接由列声明的 header 派生。
    check_csv_header(client, "/api/reports/stock-balance?format=csv",
                     "商品编码,商品名称,单位,仓库编码,仓库名称,数量,金额（元）");
    check_csv_header(client, 
        "/api/reports/inventory-summary?format=csv",
        "商品编码,商品名称,单位,期初数量,期初金额（元）,入库数量,入库金额（元）,出库数量,"
        "出库金额（元）,其他调整（元）,期末数量,期末金额（元）");
    check_csv_header(client, 
        "/api/reports/goods-flow?format=csv",
        "商品编码,商品名称,单位,仓库编码,仓库名称,期初数量,收入数量,发出数量,期末数量,"
        "收入金额（元）,发出金额（元）,其他调整（元）");
    check_csv_header(client, "/api/reports/other-flow-summary?format=csv",
                     "业务类型,入库数量,入库金额（元）,出库数量,出库金额（元）");
    check_csv_header(client, "/api/reports/purchase-summary?format=csv",
                     "供应商,入库数量,入库金额（元）,退货额（元）,净数量,净金额（元）,"
                     "入库均价（元）");
    check_csv_header(client, "/api/reports/purchase-summary?by=item&format=csv",
                     "商品编码,商品名称,规格,单位,入库数量,入库金额（元）,退货额（元）,"
                     "净数量,净金额（元）,入库均价（元）");
    check_csv_header(client, "/api/reports/purchase-detail?format=csv",
                     "日期,单号,类型,供应商,商品编码,商品名称,规格,单位,仓库,数量,"
                     "单价（元）,金额（元）");
    check_csv_header(client, "/api/reports/stock-ledger?format=csv",
                     "时间,类型,业务类型,单据号,商品编码,商品名称,仓库,数量,金额（元）");
    check_csv_header(client, "/api/reports/sales-detail?format=csv",
                     "日期,单号,客户,业务员,商品编码,商品名称,规格,单位,数量,单价（元）,"
                     "金额（元）,成本（元）,毛利（元）");
    check_csv_header(client, "/api/reports/sales-summary?format=csv",
                     "客户,单数,销售数量,销售额（元）,退货额（元）,净销售额（元）,成本（元）,"
                     "毛利（元）,毛利率,销售额占比");
    check_csv_header(client, "/api/reports/sales-summary?dimension=salesperson&format=csv",
                     "业务员,单数,客户数,销售数量,销售额（元）,退货额（元）,净销售额（元）,"
                     "成本（元）,毛利（元）,毛利率,销售额占比");
    check_csv_header(client, "/api/reports/fund-ledger?format=csv",
                     "日期,单号,类型,往来单位,结算方式,经办人,摘要,收入（元）,支出（元）,"
                     "余额（元）");
    check_csv_header(client, "/api/reports/fund-balances?format=csv",
                     "账户编码,账户名称,类型,期初（元）,累计收入（元）,累计支出（元）,"
                     "余额（元）");
    check_csv_header(client, "/api/reports/ar-ap-aging?format=csv",
                     "往来单位,方向,合计（元）,未到期（元）,1-30 天（元）,31-60 天（元）,"
                     "61-90 天（元）,90 天以上（元）");
    if (!community) {
      check_csv_header(client, "/api/reports/sales-profit?format=csv",
                       "商品编码,商品名称,单位,销售数量,销售收入（元）,销售成本（元）,"
                       "毛利（元）,毛利率");
    }
}

void check_stock_balance_json(ApiContext& api) {
  auto& client = *api.client;
  const bool community = api.community;
    {
      const auto res = client.Get("/api/reports/stock-balance");
      check(res && res->status == 200, "库存余额 JSON 应返回 200");
      if (res) {
        const auto rows = nlohmann::json::parse(res->body);
        check(rows.is_array() && !rows.empty(), "库存余额 JSON 应有数据行");
        if (rows.is_array() && !rows.empty()) {
          const auto& row = rows.front();
          check_row_keys(row,
                         {"item_id", "item_code", "item_name", "unit", "warehouse_code",
                          "warehouse_name", "qty", "amount_cents"},
                         "库存余额");
          check(row.contains("qty") && row["qty"].is_string(), "库存余额 qty 应为字符串");
          check(row.contains("amount_cents") && row["amount_cents"].is_number_integer(),
                "库存余额 amount_cents 应为整数分");
          check(row.contains("item_id") && row["item_id"].is_number_integer(),
                "库存余额 item_id 应为整数");
        }
      }
    }
    {
      const auto res = client.Get("/api/reports/inventory-summary");
      check(res && res->status == 200, "进销存汇总 JSON 应返回 200");
      if (res) {
        const auto rows = nlohmann::json::parse(res->body);
        check(rows.is_array() && !rows.empty(), "进销存汇总 JSON 应有数据行");
        if (rows.is_array() && !rows.empty()) {
          const auto& row = rows.front();
          check_row_keys(row,
                         {"item_id", "item_code", "item_name", "unit", "opening_qty",
                          "in_qty", "out_qty", "closing_qty", "opening_amount_cents",
                          "in_amount_cents", "out_amount_cents", "adjust_amount_cents",
                          "closing_amount_cents"},
                         "进销存汇总");
          check(row.contains("opening_qty") && row["opening_qty"].is_string(),
                "进销存汇总数量应为字符串");
        }
      }
    }
}

void check_inventory_summary_json(ApiContext& api) {
  auto& client = *api.client;
  const bool community = api.community;
    {
      const auto res = client.Get("/api/reports/goods-flow");
      check(res && res->status == 200, "收发明细 JSON 应返回 200");
      if (res) {
        const auto rows = nlohmann::json::parse(res->body);
        check(rows.is_array() && !rows.empty(), "收发明细 JSON 应有数据行");
        if (rows.is_array() && !rows.empty()) {
          check_row_keys(rows.front(),
                         {"item_id", "item_code", "item_name", "unit", "warehouse_code",
                          "warehouse_name", "opening_qty", "in_qty", "out_qty",
                          "closing_qty", "in_amount_cents", "out_amount_cents",
                          "adjust_amount_cents"},
                         "收发明细");
        }
      }
    }
}

void check_goods_flow_json(ApiContext& api) {
  auto& client = *api.client;
  const bool community = api.community;
    {
      const auto res = client.Get("/api/reports/other-flow-summary");
      check(res && res->status == 200, "其他出入库汇总 JSON 应返回 200");
      if (res) {
        const auto rows = nlohmann::json::parse(res->body);
        check(rows.is_array(), "其他出入库汇总 JSON 应为数组");
        if (rows.is_array() && !rows.empty()) {
          check_row_keys(rows.front(),
                         {"category", "in_qty", "in_amount_cents", "out_qty",
                          "out_amount_cents"},
                         "其他出入库汇总");
          check(rows.front().contains("category") && rows.front()["category"].is_string(),
                "其他出入库汇总 category 应为原始字符串");
        }
      }
    }
}

void check_purchase_summary_json(ApiContext& api) {
  auto& client = *api.client;
  const bool community = api.community;
    {
      const auto res = client.Get("/api/reports/purchase-summary");
      check(res && res->status == 200, "采购汇总（按供应商）JSON 应返回 200");
      if (res) {
        const auto body = nlohmann::json::parse(res->body);
        check(body.is_object() && body.contains("rows") && body.contains("totals"),
              "采购汇总 JSON 应为 rows+totals 信封");
        if (body.contains("rows") && body["rows"].is_array() && !body["rows"].empty()) {
          const auto& row = body["rows"].front();
          check_row_keys(row,
                         {"partner_id", "supplier", "in_qty", "in_amount_cents",
                          "return_amount_cents", "qty", "amount_cents", "has_inbound",
                          "avg_price_cents"},
                         "采购汇总（供应商）");
          check(row.contains("has_inbound") && row["has_inbound"].is_boolean(),
                "采购汇总 has_inbound 应为布尔");
          check(row.contains("avg_price_cents") &&
                    (row["avg_price_cents"].is_null() ||
                     row["avg_price_cents"].is_number_integer()),
                "采购汇总 avg_price_cents 应为 null 或整数分");
        }
        if (body.contains("totals")) {
          check_row_keys(body["totals"],
                         {"in_qty", "in_amount_cents", "return_amount_cents", "qty",
                          "amount_cents", "has_inbound", "avg_price_cents"},
                         "采购汇总合计");
        }
      }
    }
}

void check_purchase_by_item_json(ApiContext& api) {
  auto& client = *api.client;
  const bool community = api.community;
    {
      const auto res = client.Get("/api/reports/purchase-summary?by=item");
      check(res && res->status == 200, "采购汇总（按商品）JSON 应返回 200");
      if (res) {
        const auto body = nlohmann::json::parse(res->body);
        if (body.contains("rows") && body["rows"].is_array() && !body["rows"].empty()) {
          check_row_keys(body["rows"].front(),
                         {"item_id", "item_code", "item_name", "spec", "unit", "in_qty",
                          "in_amount_cents", "return_amount_cents", "qty", "amount_cents",
                          "has_inbound", "avg_price_cents"},
                         "采购汇总（商品）");
        }
      }
    }
}

void check_purchase_detail_json(ApiContext& api) {
  auto& client = *api.client;
  const bool community = api.community;
    {
      const auto res = client.Get("/api/reports/purchase-detail");
      check(res && res->status == 200, "采购明细 JSON 应返回 200");
      if (res) {
        const auto body = nlohmann::json::parse(res->body);
        check(body.contains("rows") && body["rows"].is_array(),
              "采购明细 JSON 应包含 rows 数组");
        if (body.contains("rows") && body["rows"].is_array() && !body["rows"].empty()) {
          const auto& row = body["rows"].front();
          check_row_keys(row,
                         {"date", "doc_no", "kind", "supplier", "item_id", "item_code",
                          "item_name", "spec", "unit", "warehouse_name", "qty",
                          "price_cents", "amount_cents"},
                         "采购明细");
          check(row.contains("qty") && row["qty"].is_string(), "采购明细 qty 应为字符串");
        }
        if (body.contains("totals")) {
          check_row_keys(body["totals"], {"qty", "amount_cents"}, "采购明细合计");
        }
      }
    }
}

void check_stock_ledger_json(ApiContext& api) {
  auto& client = *api.client;
  const bool community = api.community;
    {
      const auto res = client.Get("/api/reports/stock-ledger");
      check(res && res->status == 200, "库存流水 JSON 应返回 200");
      if (res) {
        const auto body = nlohmann::json::parse(res->body);
        check(body.contains("rows") && body["rows"].is_array() && !body["rows"].empty(),
              "库存流水 JSON 应有数据行");
        if (body.contains("rows") && body["rows"].is_array() && !body["rows"].empty()) {
          const auto& row = body["rows"].front();
          check_row_keys(row,
                         {"id", "biz_time", "biz_type", "biz_type_label", "is_reverse",
                          "biz_category", "doc_no", "doc_date", "item_code", "item_name",
                          "warehouse_name", "qty", "amount_cents"},
                         "库存流水");
          check(row.contains("is_reverse") && row["is_reverse"].is_boolean(),
                "库存流水 is_reverse 应为布尔");
          check(row.contains("qty") && row["qty"].is_string(), "库存流水 qty 应为字符串");
        }
      }
    }
}

void check_sales_detail_json(ApiContext& api) {
  auto& client = *api.client;
  const bool community = api.community;
    {
      const auto res = client.Get("/api/reports/sales-detail");
      check(res && res->status == 200, "销售明细 JSON 应返回 200");
      if (res) {
        const auto body = nlohmann::json::parse(res->body);
        check(body.contains("rows") && body.contains("totals"), "销售明细应保留 rows+totals 结构");
        if (body.contains("totals")) {
          check_row_keys(body["totals"], {"qty", "amount_cents", "cost_cents", "profit_cents"},
                         "销售明细合计");
        }
      }
    }
}

void check_fund_ledger_json(ApiContext& api) {
  auto& client = *api.client;
  const bool community = api.community;
    {
      const auto res = client.Get("/api/reports/fund-ledger");
      check(res && res->status == 200, "资金流水 JSON 应返回 200");
      if (res) check(nlohmann::json::parse(res->body).is_array(), "资金流水 JSON 应为数组");
    }
}

void check_fund_balances_json(ApiContext& api) {
  auto& client = *api.client;
  const bool community = api.community;
    {
      const auto res = client.Get("/api/reports/fund-balances");
      check(res && res->status == 200, "账户余额 JSON 应返回 200");
      if (res) check(nlohmann::json::parse(res->body).is_array(), "账户余额 JSON 应为数组");
    }
}

void check_ar_ap_aging_json(ApiContext& api) {
  auto& client = *api.client;
  const bool community = api.community;
    {
      const auto res = client.Get("/api/reports/ar-ap-aging");
      check(res && res->status == 200, "账龄 JSON 应返回 200");
      if (res) check(nlohmann::json::parse(res->body).is_array(), "账龄 JSON 应为数组");
    }
}

void check_sales_summary_json(ApiContext& api) {
  auto& client = *api.client;
  const bool community = api.community;
    {
      const auto res = client.Get("/api/reports/sales-summary");
      check(res && res->status == 200, "销售报表 JSON 应返回 200");
      if (res) {
        const auto body = nlohmann::json::parse(res->body);
        check(body.is_object() && body.contains("rows") && body.contains("totals"),
              "销售报表 JSON 应为 rows+totals 信封");
        if (body.contains("totals")) {
          check_row_keys(body["totals"],
                         {"orders", "qty", "sales_cents", "return_cents", "net_cents",
                          "cost_cents", "profit_cents", "margin"},
                         "销售报表合计");
        }
      }
    }
}

void check_sales_profit_json(ApiContext& api) {
  auto& client = *api.client;
  const bool community = api.community;
    if (!community) {
      const auto res = client.Get("/api/reports/sales-profit");
      check(res && res->status == 200, "销售毛利 JSON 应返回 200");
      if (res) check(nlohmann::json::parse(res->body).is_array(), "销售毛利 JSON 应为数组");
    }
}

void stage_export_columns(ApiContext& api, ApiState&) {
  check_csv_headers(api);
  check_stock_balance_json(api);
  check_inventory_summary_json(api);
  check_goods_flow_json(api);
  check_purchase_summary_json(api);
  check_purchase_by_item_json(api);
  check_purchase_detail_json(api);
  check_stock_ledger_json(api);
  check_sales_detail_json(api);
  check_fund_ledger_json(api);
  check_fund_balances_json(api);
  check_ar_ap_aging_json(api);
  check_sales_summary_json(api);
  check_sales_profit_json(api);
}

}  // namespace xiaotu::test_api
