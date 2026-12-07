#include "api_test_support.h"

namespace xiaotu::test_api {

void stage_diagnostics(ApiContext& api, ApiState& state) {
  auto& client = *api.client;
  const auto& dir = api.dir;
  // 诊断信息：只读、无敏感字段、数值与当前库一致。
  const auto diagnostic = client.Get("/api/diagnostics");
  check(diagnostic && diagnostic->status == 200, "诊断信息应返回 200");
  if (diagnostic) {
    const auto data = nlohmann::json::parse(diagnostic->body);
    check(data.value("schema_version", 0) == 40, "诊断信息里的 schema 应为 40");
    check(data.value("migrations", 0) == 40, "诊断信息里的迁移条数应为 40");
    check(data.value("mode", "") == "server", "网络版诊断信息 mode 应为 server");
    check(!data.value("data_dir", "").empty(), "诊断信息应包含数据目录");
    check(data.value("backup_dir", "") == (dir / "backups").string(),
          "诊断信息应包含解析后的备份目录（默认 <数据目录>/backups）");
    check(data.value("database_bytes", 0LL) > 0, "诊断信息应包含大于 0 的数据库大小");
    check(data.value("listen", "").rfind("127.0.0.1:", 0) == 0, "诊断信息应包含监听地址");
    check(data.value("user", "") == "admin" && data.value("role", "") == "admin",
          "诊断信息应包含当前用户与角色");
    check(data.contains("build") && data["build"].contains("compiler"),
          "诊断信息应包含编译器与构建时间");
    check(!data.contains("password") && !data.contains("token") && !data.contains("csrf"),
          "诊断信息不应包含口令、令牌或 CSRF");

    // relayup 能力快照：字段齐全且与构建策略一致（off 不能声称已链接，否则发布包会
    // 在用户点更新时才暴露不可用）。期望值由 tests/CMakeLists.txt 从同一组 CMake 变量注入。
    check(data.contains("relayup") && data["relayup"].is_object(),
          "诊断信息应包含 relayup 能力快照");
    if (data.contains("relayup") && data["relayup"].is_object()) {
      const auto& relayup = data["relayup"];
      check(relayup.contains("compiled") && relayup["compiled"].is_boolean(),
            "relayup.compiled 应为布尔值");
      check(relayup.value("policy", "") == XIAOTU_TEST_EXPECT_RELAYUP_POLICY,
            "relayup.policy 应与构建策略一致");
#if XIAOTU_TEST_EXPECT_RELAYUP_COMPILED
      check(relayup.value("compiled", false),
            "构建已链接 relayup 时诊断应报告 compiled=true");
#else
      check(!relayup.value("compiled", true),
            "策略 off 时诊断应报告 compiled=false");
#endif
      check(relayup.contains("updater_present") && relayup["updater_present"].is_boolean(),
            "relayup.updater_present 应为布尔值");
      check(relayup.contains("updater_path") && relayup["updater_path"].is_string(),
            "relayup.updater_path 应为字符串");
    }
  }
}

}  // namespace xiaotu::test_api
