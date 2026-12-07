#include "api_test_support.h"

namespace xiaotu::test_api {

void run_local_mode(const fs::path& dir) {
  ApiContext api(dir, "local-smoke-token", false);
  auto& db = api.db;
  auto& client = *api.client;
  auto& port = api.port;
  auto& http = *api.http;
  const auto session = client.Post("/api/session", R"({"token":"local-smoke-token"})",
                                   "application/json");
  check(session && session->status == 200, "单机版令牌应能换取会话");
  const std::string cookie = session ? session_cookie(session) : std::string{};
  const std::string csrf = session ? body_field(session, "csrf") : std::string{};
  check(!cookie.empty() && !csrf.empty(), "令牌登录应返回会话与 CSRF");
  check(audit_count(db, "login", "", "单机令牌") == 1, "单机令牌登录应写一条审计");

  const auto replay = client.Post("/api/session", R"({"token":"local-smoke-token"})",
                                  "application/json");
  check(replay && replay->status == 401, "一次性令牌不能重复使用");

  client.set_default_headers({{"Cookie", cookie}, {"X-CSRF-Token", csrf}});
  const auto me = client.Get("/api/me");
  check(me && me->status == 200, "单机版登录后 /api/me 应返回 200");
  const auto items = client.Get("/api/items");
  check(items && items->status == 200, "单机版主数据列表应返回 200");

  const auto diagnostic = client.Get("/api/diagnostics");
  check(diagnostic && diagnostic->status == 200, "单机版诊断信息应返回 200");
  if (diagnostic) {
    const auto data = nlohmann::json::parse(diagnostic->body);
    check(data.value("mode", "") == "local", "单机版诊断信息 mode 应为 local");
    check(data.value("user", "") == "admin", "单机版诊断信息应包含当前用户");
    check(!data.value("listen", "").empty(), "单机版诊断信息应包含自动分配的监听地址");
  }

  // 本机口令端点只接受本机页面：跨站 Origin 必须拒绝，否则可被关掉口令门禁。
  {
    httplib::Client cross_site("127.0.0.1", port);
    cross_site.set_default_headers({{"Origin", "https://evil.example"}});
    const auto blocked = cross_site.Post("/api/local/password/skip", "", "text/plain");
    check(blocked && blocked->status == 403, "跨站 Origin 不应能跳过本机口令");
  }
  const auto skip = client.Post("/api/local/password/skip", "", "text/plain");
  check(skip && skip->status == 200, "本机客户端应能跳过口令设置");

  http.stop();
}

}  // namespace xiaotu::test_api
