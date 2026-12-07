#include "api_test_support.h"

namespace xiaotu::test_api {

void stage_lockout_password_part_3(ApiContext& api, ApiState& state, auto& lock_user, auto& forced, auto& wrong_old);

auto stage_lockout_password_part_1(ApiContext& api, ApiState& state) {
  auto& db = api.db;
  auto& services = api.services;
  auto& http = *api.http;
  auto& port = api.port;
  auto& client = *api.client;
  const auto& dir = api.dir;
  const bool community = api.community;
  const auto& item_body = state.item_body;
  // 登录失败锁定：连续 5 次错口令后，第 6 次即使口令正确也被拒绝。
  const auto lock_user = services.users.create(xiaotu::UserInput{.username = "lock_user",
                                                                 .display_name = "锁定测试",
                                                                 .role = "viewer",
                                                                 .active = true,
                                                                 .password = "LockPassw0rd!"});
  const std::string lock_login_ok =
      R"({"username":"lock_user","password":"LockPassw0rd!"})";
  const std::string lock_login_bad =
      R"({"username":"lock_user","password":"bad-password"})";
  httplib::Client locker("127.0.0.1", port);
  for (int attempt = 1; attempt <= 5; ++attempt) {
    const auto result = locker.Post("/api/login", lock_login_bad, "application/json");
    check(result && result->status == (attempt < 5 ? 401 : 429),
          "连续错口令第 " + std::to_string(attempt) + " 次的响应状态应正确");
  }
  // 之前 admin 的一次错口令也算在内，共 6 条「口令错误」。
  check(audit_count(db, "login_failed", "auth", "口令错误") == 6,
        "每次口令错误都应写一条登录失败审计");
  check(audit_count(db, "account_locked") == 1, "达到阈值应写一条账号锁定审计");
  check(scalar_text(db, "SELECT locked_until FROM app_user WHERE username = 'lock_user';") != "",
        "达到阈值后应写入锁定截止时间");

  auto still_locked = locker.Post("/api/login", lock_login_ok, "application/json");
  check(still_locked && still_locked->status == 429 &&
            still_locked->body.find("账号已锁定") != std::string::npos,
        "锁定期间即使口令正确也应拒绝并给出可读提示");
  check(audit_count(db, "login_failed", "auth", "账号锁定") == 1,
        "锁定期间的登录尝试应写一条账号锁定原因的失败审计");

  // 锁定到期后可登录，且成功登录清零计数与锁定时间。
  db.write([&](xiaotu::Conn& conn) {
    xiaotu::exec_sql(conn,
                     "UPDATE app_user SET locked_until = datetime('now', 'localtime',"
                     " '-1 minute') WHERE username = 'lock_user';");
  });
  auto recovered = locker.Post("/api/login", lock_login_ok, "application/json");
  return std::tuple{lock_user, std::move(recovered)};
}

void stage_lockout_password_part_2(ApiContext& api, ApiState& state, auto& lock_user, auto& recovered) {
  auto& db = api.db;
  auto& services = api.services;
  auto& http = *api.http;
  auto& port = api.port;
  auto& client = *api.client;
  const auto& dir = api.dir;
  const bool community = api.community;
  const auto& item_body = state.item_body;
  check(recovered && recovered->status == 200, "锁定到期后正确口令应能登录");
  check(scalar_text(db, "SELECT CAST(failed_count AS TEXT) FROM app_user"
                        " WHERE username = 'lock_user';") == "0",
        "登录成功应清零失败计数");
  check(scalar_text(db, "SELECT locked_until FROM app_user WHERE username = 'lock_user';").empty(),
        "登录成功应清除锁定截止时间");

  // 管理员重置口令：清零计数并强制改密，改密前访问业务接口被拒。
  auto reset = client.Put(
      "/api/users/" + std::to_string(lock_user.id),
      R"({"username":"lock_user","display_name":"锁定测试","role":"viewer","active":true,)"
      R"("password":"ResetPassw0rd!"})",
      "application/json");
  check(reset && reset->status == 200, "管理员重置口令应返回 200");
  check(scalar_text(db, "SELECT CAST(must_change_password AS TEXT) FROM app_user"
                        " WHERE username = 'lock_user';") == "1",
        "管理员重置口令后应置强制改密标记");

}

void stage_lockout_password_part_3(ApiContext& api, ApiState& state, auto& lock_user) {
  auto& db = api.db;
  auto& services = api.services;
  auto& http = *api.http;
  auto& port = api.port;
  auto& client = *api.client;
  const auto& dir = api.dir;
  const bool community = api.community;
  const auto& item_body = state.item_body;
  httplib::Client forced("127.0.0.1", port);
  auto forced_login = forced.Post(
      "/api/login", R"({"username":"lock_user","password":"ResetPassw0rd!"})",
      "application/json");
  check(forced_login && forced_login->status == 200, "重置后的临时口令应能登录");
  check(forced_login &&
            nlohmann::json::parse(forced_login->body).value("must_change_password", false),
        "登录响应应告知前端必须改密");
  forced.set_default_headers({{"Cookie", forced_login ? session_cookie(forced_login) : ""},
                              {"X-CSRF-Token", body_field(forced_login, "csrf")}});
  auto forced_items = forced.Get("/api/items");
  check(forced_items && forced_items->status == 403 &&
            nlohmann::json::parse(forced_items->body).value("code", "") == "MUST_CHANGE_PASSWORD",
        "改密前访问业务接口应返回 MUST_CHANGE_PASSWORD");
  auto forced_me = forced.Get("/api/me");
  check(forced_me && forced_me->status == 200 &&
            nlohmann::json::parse(forced_me->body).value("must_change_password", false),
        "改密前仍应能读取自身信息");

  auto wrong_old = forced.Post(
      "/api/password/change",
      R"({"old_password":"not-the-old-one","new_password":"ChangedPassw0rd!"})",
      "application/json");
  check(wrong_old && wrong_old->status != 200, "原口令不正确时应拒绝改密");

  auto changed = forced.Post(
      "/api/password/change",
      R"({"old_password":"ResetPassw0rd!","new_password":"ChangedPassw0rd!"})",
      "application/json");
  check(changed && changed->status == 200, "正确原口令应能改密");
  check(changed && !body_field(changed, "csrf").empty(), "改密成功应换发新的 CSRF 令牌");
  check(audit_count(db, "change_password", "user", "口令已修改") == 1,
        "改密成功应写一条审计");
  forced.set_default_headers({{"Cookie", changed ? session_cookie(changed) : ""},
                              {"X-CSRF-Token", body_field(changed, "csrf")}});
  auto items_after = forced.Get("/api/items");
  check(items_after && items_after->status == 200, "改密后业务接口应恢复正常");

  httplib::Client relogin("127.0.0.1", port);
  auto new_login = relogin.Post(
      "/api/login", R"({"username":"lock_user","password":"ChangedPassw0rd!"})",
      "application/json");
  check(new_login && new_login->status == 200, "改密后新口令应能登录");
  check(new_login &&
            !nlohmann::json::parse(new_login->body).value("must_change_password", true),
        "改密后登录不应再要求改密");
}

void stage_lockout_password(ApiContext& api, ApiState& state) {
  auto [lock_user, recovered] = stage_lockout_password_part_1(api, state);
  stage_lockout_password_part_2(api, state, lock_user, recovered);
  stage_lockout_password_part_3(api, state, lock_user);
}

}  // namespace xiaotu::test_api
