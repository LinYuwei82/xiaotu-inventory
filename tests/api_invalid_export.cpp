#include "api_test_support.h"

namespace xiaotu::test_api {

void stage_invalid_export(ApiContext& api, ApiState& state) {
  auto& db = api.db;
  auto& client = *api.client;
  // 非法查询参数应报 400，而不是让 stoll/stoi 抛成 500；limit 溢出也不能回绕成「不限行数」。
  {
    const auto bad_id = client.Get("/api/reports/stock-ledger?item_id=abc");
    check(bad_id && bad_id->status == 400, "非法 item_id 应返回 400");
    const auto bad_limit = client.Get("/api/reports/stock-ledger?limit=4294967296");
    check(bad_limit && bad_limit->status == 400, "limit 超出 int 范围应返回 400");
    // S1/S2 回归：裸 stoll 站点（库存流水查询、路径 id 超长）不得冒泡 500。
    const auto bad_stock = client.Get("/api/stock/ledger?item_id=abc");
    check(bad_stock && bad_stock->status == 400, "库存流水非法 item_id 应返回 400");
    const auto huge_path = client.Get("/api/items/99999999999999999999");
    check(huge_path && (huge_path->status == 400 || huge_path->status == 404) &&
              huge_path->body.find("stoll") == std::string::npos,
          "路径 id 超出 int64 应返回 400/404 而非 500");
  }

  const auto csv = client.Get("/api/reports/stock-balance?format=csv");
  check(csv && csv->status == 200 && csv->get_header_value("Content-Type").rfind("text/csv", 0) == 0,
        "库存余额导出 CSV 应返回 200");
  const auto xlsx = client.Get("/api/items/export?format=xlsx");
  check(xlsx && xlsx->status == 200, "主数据导出 XLSX 应返回 200");
  check(audit_count(db, "export") == 2, "两次导出应各写一条审计");

  // CSV 公式注入：= 开头的名称必须转成文本，否则在表格软件里会被当公式执行。
  {
    const auto danger = client.Post(
        "/api/items", R"({"code":"SMOKE3","name":"=1+1","unit_id":1})", "application/json");
    check(danger && danger->status == 200, "公式样名称应能正常入库");
    const auto danger_csv = client.Get("/api/items/export?format=csv");
    check(danger_csv && danger_csv->status == 200, "主数据导出 CSV 应返回 200");
    if (danger_csv) {
      check(danger_csv->body.find("'=1+1") != std::string::npos,
            "CSV 中公式样文本应加前导单引号");
    }
  }

}

}  // namespace xiaotu::test_api
