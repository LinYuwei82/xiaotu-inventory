#include "api_test_support.h"

namespace xiaotu::test_api {

static void check_row_keys(const nlohmann::json& row,
                           const std::vector<std::string>& keys,
                           const std::string& label) {
  check(row.is_object() && row.size() == keys.size(),
        label + " 字段数应与列声明一致（实际 " + std::to_string(row.size()) + "）");
  for (const auto& key : keys) check(row.contains(key), label + " 应包含字段 " + key);
}

static void check_purchase_detail(httplib::Client& client) {
  const auto detail = client.Get("/api/reports/purchase-detail");
  check(detail && detail->status == 200, "采购明细 JSON 应返回 200");
  if (!detail) return;
  const auto body = nlohmann::json::parse(detail->body);
  check(body.contains("rows") && body["rows"].is_array() && !body["rows"].empty(),
        "采购明细 JSON 应有数据行");
  if (!body.contains("rows") || !body["rows"].is_array() || body["rows"].empty()) return;
  const auto& row = body["rows"].front();
  check_row_keys(row,
                 {"date", "doc_no", "kind", "supplier", "item_id", "item_code", "item_name",
                  "spec", "unit", "warehouse_name", "qty", "price_cents", "amount_cents"},
                 "采购明细");
  check(row.contains("qty") && row["qty"].is_string(), "采购明细 qty 应为字符串");
}

static void check_purchase_summary(httplib::Client& client) {
  const auto summary = client.Get("/api/reports/purchase-summary");
  check(summary && summary->status == 200, "采购汇总 JSON 应返回 200");
  if (!summary) return;
  const auto body = nlohmann::json::parse(summary->body);
  check(body.contains("rows") && body["rows"].is_array() && !body["rows"].empty(),
        "采购汇总 JSON 应有数据行");
  if (!body.contains("rows") || !body["rows"].is_array() || body["rows"].empty()) return;
  const auto& row = body["rows"].front();
  check_row_keys(row,
                 {"partner_id", "supplier", "in_qty", "in_amount_cents",
                  "return_amount_cents", "qty", "amount_cents", "has_inbound",
                  "avg_price_cents"},
                 "采购汇总（供应商）");
  check(row.contains("has_inbound") && row["has_inbound"].is_boolean(),
        "采购汇总 has_inbound 应为布尔");
}

static void check_sales_profit(httplib::Client& client, bool community) {
  const auto response = client.Get("/api/reports/sales-profit");
  if (community) {
    check(response && response->status == 403 &&
              response->body.find("FEATURE_UNAVAILABLE") != std::string::npos,
          "社区版销售毛利接口应明确拒绝");
  } else {
    check(response && response->status == 200, "销售毛利报表应返回 200");
  }
}

static void check_dashboard(httplib::Client& client, bool community) {
  const auto response = client.Get("/api/reports/dashboard");
  if (community) {
    check(response && response->status == 403 &&
              response->body.find("FEATURE_UNAVAILABLE") != std::string::npos,
          "社区版经营看板接口应明确拒绝");
  } else {
    check(response && response->status == 200, "经营看板应返回 200");
  }
}

void stage_purchase_report(ApiContext& api, ApiState&) {
  auto& client = *api.client;
  check_purchase_detail(client);
  check_purchase_summary(client);
  check_sales_profit(client, api.community);
  check_dashboard(client, api.community);
  const auto restored =
      client.Put("/api/settings", R"({"cost_basis":"INCLUSIVE"})", "application/json");
  check(restored && restored->status == 200 &&
            nlohmann::json::parse(restored->body).value("cost_basis", "") == "INCLUSIVE",
        "成本口径应能切回含税价");
}

}  // namespace xiaotu::test_api
