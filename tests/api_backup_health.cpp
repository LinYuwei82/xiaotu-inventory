#include "api_test_support.h"

namespace xiaotu::test_api {

void stage_backup_health(ApiContext& api, ApiState& state) {
  auto& db = api.db;
  auto& client = *api.client;
  const auto& dir = api.dir;
  // 写入一份同时包含成功与失败的状态文件，验证两类状态可区分且不泄漏路径。
  std::filesystem::create_directories(dir / "backups");
  {
    std::ofstream status(dir / "backups" / "backup-status.json");
    status << R"({"last_success":{"at":"2026-11-13 09:00:00",)"
              R"("file":"app-20261113-090000-daily.db","bytes":4096},)"
              R"("last_failure":{"at":"2026-11-12 02:30:00","reason":"磁盘已满"},)"
              R"("schema_version":26})";
  }
  {
    std::ofstream fake(dir / "backups" / "app-20261113-090000-daily.db");
    fake << "";
  }
  const auto health_after = client.Get("/api/health");
  const nlohmann::json backup_after =
      health_after ? nlohmann::json::parse(health_after->body)["backup"] : nlohmann::json{};
  check(backup_after["last_success"].is_object() && backup_after["last_failure"].is_object(),
        "health 应分别返回最近成功与最近失败");
  check(backup_after["last_success"].value("file", "").find('/') == std::string::npos,
        "备份文件名不应包含目录");
  check(backup_after.value("count", -1) == 1, "health 应统计可用备份数");
  check(health_after && health_after->body.find(dir.string()) == std::string::npos,
        "health 备份状态不应包含数据目录绝对路径");

}

}  // namespace xiaotu::test_api
