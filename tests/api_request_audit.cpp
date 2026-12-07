#include "api_test_support.h"

namespace xiaotu::test_api {

static void check_request_and_ip_filters(httplib::Client& client) {
  const auto by_request = client.Get("/api/audit-logs?request_id=smoke-audit-req");
  check(by_request && by_request->status == 200, "按请求号筛选审计应返回 200");
  if (by_request) {
    const auto body = nlohmann::json::parse(by_request->body);
    bool matched = body.value("total", 0) >= 1;
    for (const auto& row : body["items"]) {
      matched = matched && row.value("request_id", "") == "smoke-audit-req" &&
                row.value("client_ip", "") == "127.0.0.1";
    }
    check(matched, "同一请求号的多条审计应能一起筛出，且带出来源 IP");
  }
  const auto by_ip = client.Get("/api/audit-logs?client_ip=127.0.0.1&page_size=200");
  check(by_ip && by_ip->status == 200, "按来源 IP 筛选审计应返回 200");
  if (!by_ip) return;
  const auto body = nlohmann::json::parse(by_ip->body);
  bool all_local = body.value("total", 0) >= 1;
  for (const auto& row : body["items"]) {
    all_local = all_local && row.value("client_ip", "") == "127.0.0.1";
  }
  check(all_local, "按来源 IP 筛选应只返回该 IP 的审计");
}

static void check_cli_and_legacy_rows(ApiContext& api) {
  auto& client = *api.client;
  api.services.db.write([&](xiaotu::Conn& conn) {
    xiaotu::audit_write(conn, "restore", "backup", 0, "", "CLI 恢复测试");
  });
  const auto cli = client.Get("/api/audit-logs?entity=backup");
  check(cli && cli->status == 200, "CLI 审计查询应返回 200");
  if (cli) {
    const auto body = nlohmann::json::parse(cli->body);
    bool found = false;
    for (const auto& row : body["items"]) {
      if (row.value("action", "") == "restore") {
        found = row.value("client_ip", "x").empty() && row.value("request_id", "x").empty();
      }
    }
    check(found, "CLI 产生的审计来源 IP 与请求号应为空");
  }
  api.services.db.write([&](xiaotu::Conn& conn) {
    xiaotu::exec_sql(conn,
                     "INSERT INTO audit_log (at, actor, action, entity, entity_id, entity_no,"
                     " detail) VALUES ('2026-01-01 00:00:00', 'system', 'legacy', 'item', 0, '',"
                     " '历史行');");
  });
  const auto legacy = client.Get("/api/audit-logs?entity=item&page_size=200");
  if (!legacy) return;
  bool legacy_ok = false;
  const auto body = nlohmann::json::parse(legacy->body);
  for (const auto& row : body["items"]) {
    if (row.value("action", "") == "legacy") {
      legacy_ok = row.value("client_ip", "x").empty() && row.value("request_id", "x").empty();
    }
  }
  check(legacy->status == 200 && legacy_ok, "旧审计行两列为空且读取不报错");
}

static void check_audit_exports(httplib::Client& client) {
  const auto csv = client.Get("/api/audit-logs/export?format=csv&request_id=smoke-audit-req");
  check(csv && csv->status == 200 && csv->body.find("来源 IP") != std::string::npos &&
            csv->body.find("smoke-audit-req") != std::string::npos,
        "审计 CSV 导出应带来源 IP 与请求号");
  const auto xlsx = client.Get("/api/audit-logs/export?format=xlsx&request_id=smoke-audit-req");
  check(xlsx && xlsx->status == 200, "审计 XLSX 导出应返回 200");
}

void stage_request_audit(ApiContext& api, ApiState& state) {
  nlohmann::json doc{
      {"doc_type", "OTH_IN"}, {"warehouse_id", 1}, {"doc_date", xiaotu::today_text()},
      {"partner", "审计来源测试"}, {"request_id", "smoke-audit-req"},
      {"lines", nlohmann::json::array({{{"item_id", state.item_body.value("id", 0LL)},
                                        {"qty", 1}, {"price_cents", 100}}})},
  };
  const auto created = api.client->Post("/api/documents", doc.dump(), "application/json");
  check(created && created->status == 200, "带请求号的单据创建应成功");
  check_request_and_ip_filters(*api.client);
  check_cli_and_legacy_rows(api);
  check_audit_exports(*api.client);
}

}  // namespace xiaotu::test_api
