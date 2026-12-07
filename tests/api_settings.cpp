#include "api_test_support.h"

namespace xiaotu::test_api {

void stage_settings_part_2(ApiContext& api, ApiState& state, auto& settings, auto& timeout_saved);

auto stage_settings_part_1(ApiContext& api, ApiState& state) {
  auto& db = api.db;
  auto& services = api.services;
  auto& http = *api.http;
  auto& port = api.port;
  auto& client = *api.client;
  const auto& dir = api.dir;
  const bool community = api.community;
  const auto& item_body = state.item_body;
  // 系统参数：默认三项为空，保存后回读一致，每个变化的键各一条审计。
  auto settings = client.Get("/api/settings");
  check(settings && settings->status == 200, "系统参数读取应返回 200");
  if (settings) {
    const auto company = nlohmann::json::parse(settings->body).value("company", nlohmann::json::object());
    check(company.contains("name") && company.contains("phone") && company.contains("address"),
          "系统参数应返回公司抬头三项");
    check(company.value("name", "").empty(), "公司名称初始应为空");
  }
  auto saved = client.Put(
      "/api/settings",
      R"({"company":{"name":"冒烟公司","phone":"010-1234","address":"测试路 1 号"}})",
      "application/json");
  check(saved && saved->status == 200, "保存系统参数应返回 200");
  if (saved) {
    const auto company = nlohmann::json::parse(saved->body).value("company", nlohmann::json::object());
    check(company.value("name", "") == "冒烟公司" && company.value("phone", "") == "010-1234" &&
              company.value("address", "") == "测试路 1 号",
          "保存后应返回新的公司抬头");
  }
  check(audit_count(db, "update", "setting") == 3, "三个变化的参数键应各写一条审计");

  auto toggled = client.Put("/api/settings", R"({"allow_negative_stock":true})",
                                  "application/json");
  check(toggled && toggled->status == 200 &&
            nlohmann::json::parse(toggled->body).value("allow_negative_stock", false),
        "开启负库存开关后应返回 true");
  auto settings_after = client.Get("/api/settings");
  check(settings_after && settings_after->status == 200 &&
            nlohmann::json::parse(settings_after->body).value("allow_negative_stock", false),
        "重新读取应看到负库存开关为开启");
  check(audit_count(db, "update", "setting") == 4, "开关变化应再写一条审计");
  client.Put("/api/settings", R"({"allow_negative_stock":false})", "application/json");
  check(audit_count(db, "update", "setting") == 5, "关回开关也应写一条审计");

  auto timeout_saved = client.Put(
      "/api/settings",
      R"({"session_idle_minutes":45,"session_absolute_hours":10})", "application/json");
  return std::tuple{std::move(settings), std::move(timeout_saved)};
}

void stage_settings_part_2(ApiContext& api, ApiState& state, auto& settings, auto& timeout_saved) {
  auto& db = api.db;
  auto& services = api.services;
  auto& http = *api.http;
  auto& port = api.port;
  auto& client = *api.client;
  const auto& dir = api.dir;
  const bool community = api.community;
  const auto& item_body = state.item_body;
  check(timeout_saved && timeout_saved->status == 200, "保存会话超时应返回 200");
  if (timeout_saved) {
    const auto data = nlohmann::json::parse(timeout_saved->body);
    check(data.value("session_idle_minutes", 0) == 45 &&
              data.value("session_absolute_hours", 0) == 10,
          "应返回新的会话超时值");
  }
  check(audit_count(db, "update", "setting") == 7, "两个会话超时键应各写一条审计");

  // 参数生效：改完 session_idle_minutes 后，新签发的会话有效期应按 45 分钟。
  auto relogin_after_timeout = client.Post(
      "/api/login", R"({"username":"admin","password":"Passw0rd!"})", "application/json");
  check(relogin_after_timeout && relogin_after_timeout->status == 200,
        "修改会话超时后应能重新登录");
  if (relogin_after_timeout) {
    std::int64_t idle_minutes = -1;
    db.read([&](xiaotu::Conn& conn) {
      xiaotu::Stmt stmt(
          conn,
          "SELECT CAST((julianday(expires_at) - julianday('now', 'localtime')) * 1440 AS INTEGER)"
          " FROM app_session WHERE expires_at = (SELECT MAX(expires_at) FROM app_session);");
      if (stmt.step()) idle_minutes = stmt.i64(0);
    });
    check(idle_minutes >= 43 && idle_minutes <= 46,
          "新会话空闲有效期应按设置签发（约 45 分钟）");
    client.set_default_headers({{"Cookie", session_cookie(relogin_after_timeout)},
                                {"X-CSRF-Token", body_field(relogin_after_timeout, "csrf")}});
  }

  // 公司抬头已有保存/读回用例；这里补超长校验，失败请求不应改动现有值。
  const std::string too_long(101, 'x');
  auto company_rejected = client.Put(
      "/api/settings",
      nlohmann::json{{"company", nlohmann::json{{"name", too_long}}}}.dump(),
      "application/json");
  check(company_rejected && company_rejected->status == 400, "公司名称超长应被拒绝");
  auto company_after_reject = client.Get("/api/settings");
  check(company_after_reject && company_after_reject->status == 200 &&
            nlohmann::json::parse(company_after_reject->body)["company"].value("name", "") ==
                "冒烟公司",
        "超长请求失败后公司抬头应保持不变");
}

void stage_settings(ApiContext& api, ApiState& state) {
  auto [settings, timeout_saved] = stage_settings_part_1(api, state);
  stage_settings_part_2(api, state, settings, timeout_saved);
}

}  // namespace xiaotu::test_api
