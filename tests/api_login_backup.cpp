#include "api_test_support.h"

namespace xiaotu::test_api {

void stage_login_backup_part_2(ApiContext& api, ApiState& state, auto& metrics);
void stage_login_backup_part_3(ApiContext& api, ApiState& state, auto& login, auto& csrf);

auto stage_login_backup_part_1(ApiContext& api, ApiState& state) {
  auto& db = api.db;
  auto& services = api.services;
  auto& http = *api.http;
  auto& port = api.port;
  auto& client = *api.client;
  const auto& dir = api.dir;
  const bool community = api.community;
  const auto& item_body = state.item_body;
  auto anonymous = client.Get("/api/items");
  check(anonymous && anonymous->status == 401, "未登录访问主数据应返回 401");

  auto failed = client.Post("/api/login",
                                  R"({"username":"admin","password":"wrong"})",
                                  "application/json");
  check(failed && failed->status == 401, "错误口令应返回 401");
  check(audit_count(db, "login_failed") == 1, "登录失败应写一条审计");

  auto login = client.Post("/api/login",
                                 R"({"username":"admin","password":"Passw0rd!"})",
                                 "application/json");
  check(login && login->status == 200, "正确口令应登录成功");
  const std::string cookie = login ? session_cookie(login) : std::string{};
  const std::string csrf = login ? body_field(login, "csrf") : std::string{};
  check(cookie.rfind("sid=", 0) == 0 && !csrf.empty(), "登录应返回会话 Cookie 与 CSRF 令牌");
  check(audit_count(db, "login") == 1, "登录成功应写一条审计");

  client.set_default_headers({{"Cookie", cookie}, {"X-CSRF-Token", csrf}});

  // 运行指标：请求计数、延迟直方桶、数据库慢块与导出闸门状态都应可见。
  // 先发一个已鉴权的业务请求，确保累计计数不为 0（指标端点自身的请求在响应后才计入）。
  auto items_for_metrics = client.Get("/api/items");
  check(items_for_metrics && items_for_metrics->status == 200, "登录后应能读取主数据");
  auto metrics = client.Get("/api/metrics");
  check(metrics && metrics->status == 200, "/api/metrics 应返回 200");
  return std::tuple{std::move(login), csrf, std::move(metrics)};
}

void stage_login_backup_part_2(ApiContext& api, ApiState& state, auto& metrics) {
  auto& db = api.db;
  auto& services = api.services;
  auto& http = *api.http;
  auto& port = api.port;
  auto& client = *api.client;
  const auto& dir = api.dir;
  const bool community = api.community;
  const auto& item_body = state.item_body;
  if (metrics && metrics->status == 200) {
    const auto body = nlohmann::json::parse(metrics->body);
    check(body.contains("requests") && body["requests"].value("total", 0) >= 1,
          "/api/metrics 应统计请求总数");
    check(body["requests"].contains("latency_ms") &&
              body["requests"]["latency_ms"].contains("buckets"),
          "/api/metrics 应返回延迟直方桶");
    check(body.contains("sql") && body["sql"].value("blocks", 0) >= 1,
          "/api/metrics 应统计数据库访问块");
    check(body["sql"].value("slow_threshold_ms", 0) == 200,
          "/api/metrics 应返回慢 SQL 阈值");
    check(body.contains("export") && body["export"].value("limit", 0) >= 1,
          "/api/metrics 应返回导出闸门状态");
  }

  auto me = client.Get("/api/me");
  check(me && me->status == 200, "登录后 /api/me 应返回 200");
  check(me && !me->get_header_value("X-Request-Id").empty(),
        "响应应回写 X-Request-Id，便于按请求关联日志与审计");

  // 手动备份接口：管理员可执行，返回文件名/大小/时间且不含绝对路径。
  auto backup_done = client.Post("/api/backup", "", "application/json");
  check(backup_done && backup_done->status == 200, "管理员手动备份应返回 200");
  if (backup_done) {
    const auto data = nlohmann::json::parse(backup_done->body);
    check(data.value("file", "").find('/') == std::string::npos &&
              data.value("file", "").find("-manual") != std::string::npos,
          "手动备份应返回文件名且不含目录");
    check(data.value("bytes", 0LL) > 0, "手动备份应返回文件大小");
    check(data.contains("at"), "手动备份应返回完成时间");
    check(backup_done->body.find(dir.string()) == std::string::npos,
          "手动备份响应不应包含绝对路径");
  }
  check(audit_count(db, "backup", "database") >= 1, "手动备份应写审计");

  // 同一目录已有备份任务时返回 409，而不是静默成功。
  std::filesystem::create_directories(dir / "backups" / ".backup.lock");
  auto backup_busy = client.Post("/api/backup", "", "application/json");
  check(backup_busy && backup_busy->status == 409, "备份目录被占用时应返回 409");
  if (backup_busy) {
    check(nlohmann::json::parse(backup_busy->body).value("code", "") == "BACKUP_BUSY",
          "备份占用应返回 BACKUP_BUSY");
  }
  // 抢锁失败是拒绝执行而非备份失败，不应写「备份失败」审计或污染状态。
}

void stage_login_backup_part_3(ApiContext& api, ApiState& state, auto& login, auto& csrf) {
  auto& db = api.db;
  auto& services = api.services;
  auto& http = *api.http;
  auto& port = api.port;
  auto& client = *api.client;
  const auto& dir = api.dir;
  const bool community = api.community;
  const auto& item_body = state.item_body;
  check(audit_count(db, "backup", "database", "失败：") == 0,
        "抢锁失败不应写备份失败审计");
  std::filesystem::remove_all(dir / "backups" / ".backup.lock");

  // 未登录 401；无 setting.write 的只读角色 403。
  httplib::Client anonymous_backup("127.0.0.1", port);
  auto anonymous_result = anonymous_backup.Post("/api/backup", "", "application/json");
  check(anonymous_result && anonymous_result->status == 401, "未登录手动备份应返回 401");

  httplib::Client viewer("127.0.0.1", port);
  auto viewer_login = viewer.Post("/api/login",
                                        R"({"username":"backup_viewer","password":"Viewer0rd!"})",
                                        "application/json");
  check(viewer_login && viewer_login->status == 200, "只读账号应能登录");
  if (viewer_login) {
    viewer.set_default_headers({{"Cookie", session_cookie(viewer_login)},
                                {"X-CSRF-Token", body_field(viewer_login, "csrf")}});
    const auto viewer_backup = viewer.Post("/api/backup", "", "application/json");
    check(viewer_backup && viewer_backup->status == 403, "无权限角色手动备份应返回 403");
  }
}

void stage_login_backup(ApiContext& api, ApiState& state) {
  auto [login, csrf, metrics] = stage_login_backup_part_1(api, state);
  stage_login_backup_part_2(api, state, metrics);
  stage_login_backup_part_3(api, state, login, csrf);
}

}  // namespace xiaotu::test_api
