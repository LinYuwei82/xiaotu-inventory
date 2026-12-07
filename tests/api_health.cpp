#include "api_test_support.h"

namespace xiaotu::test_api {

static void check_capability_file(httplib::Client& client, int port,
                                  const nlohmann::json& health_body) {
  const auto caps = client.Get("/gen/edition_caps.js");
  check(caps && caps->status == 200, "前端能力文件应可访问");
  if (!caps) return;
  const auto begin = caps->body.find('{');
  const auto end = caps->body.rfind('}');
  check(begin != std::string::npos && end != std::string::npos, "能力文件应内嵌 JSON");
  if (begin != std::string::npos && end != std::string::npos) {
    const auto parsed = nlohmann::json::parse(caps->body.substr(begin, end - begin + 1));
    const auto code = health_body.value("edition", "");
    const auto entry = parsed["editions"].contains(code) ? parsed["editions"][code]
                                                         : nlohmann::json::object();
    check(entry.contains("features") &&
              entry["features"] == health_body["capabilities"]["features"],
          "前端能力表应与 /api/health 一致（同一源头）");
    check(parsed.value("api_version", 0) == health_body.value("api_version", 0),
          "能力文件与 health 的 API 版本应一致");
  }
  const std::string etag = caps->get_header_value("ETag");
  check(!etag.empty(), "静态资源应返回 ETag");
  check(caps->get_header_value("Cache-Control") == "no-cache",
        "静态资源应声明 Cache-Control: no-cache");
  if (etag.empty()) return;
  httplib::Client conditional("127.0.0.1", port);
  conditional.set_default_headers({{"If-None-Match", etag}});
  const auto cached = conditional.Get("/gen/edition_caps.js");
  check(cached && cached->status == 304, "命中 If-None-Match 应返回 304");
  check(cached && cached->body.empty(), "304 响应不应携带正文");
  httplib::Client stale("127.0.0.1", port);
  stale.set_default_headers({{"If-None-Match", "\"stale\""}});
  const auto reloaded = stale.Get("/gen/edition_caps.js");
  check(reloaded && reloaded->status == 200 && !reloaded->body.empty(),
        "ETag 不匹配时应返回 200 与完整正文");
}

static void check_version_negotiation(int port) {
  httplib::Client versioned("127.0.0.1", port);
  versioned.set_default_headers({{"X-API-Version", "999"}});
  const auto rejected = versioned.Get("/api/items");
  check(rejected && rejected->status == 426 &&
            rejected->body.find("API_VERSION_UNSUPPORTED") != std::string::npos,
        "不兼容的 API 版本应返回 426");
  const auto probe = versioned.Get("/api/health");
  check(probe && probe->status == 200, "health 应始终可访问以便协商");
}

static void check_initial_backup_health(const httplib::Result& health,
                                        const nlohmann::json& body, const fs::path& dir) {
  check(body.contains("backup") && body["backup"].contains("last_success") &&
            body["backup"].contains("last_failure") && body["backup"].contains("due"),
        "/api/health 应返回备份成功/失败状态");
  check(body.contains("backup") && body["backup"].value("count", -1) == 0 &&
            body["backup"]["last_success"].is_null() &&
            body["backup"]["last_failure"].is_null(),
        "/api/health 初始应无备份记录");
  check(body.contains("backup") && body["backup"].contains("database_writable") &&
            body["backup"]["database_writable"] == true,
        "/api/health 应返回数据库可写状态");
  check(body["backup"].value("backup_dir_is_custom", true) == false,
        "/api/health 应说明备份目录是否单独指定（默认未指定）");
  check(health && health->body.find(dir.string()) == std::string::npos,
        "/api/health 不应返回绝对路径");
}

void stage_health(ApiContext& api, ApiState&) {
  auto& client = *api.client;
  const auto health = client.Get("/api/health");
  check(health && health->status == 200, "网络版 /api/health 应返回 200");
  check(health && nlohmann::json::parse(health->body).contains("data_dir_warning"),
        "/api/health 应返回数据目录告警字段");
  const auto body = health ? nlohmann::json::parse(health->body) : nlohmann::json::object();
  api.community = body.value("edition", "") == "community";
  const auto [elapsed_ms, response_line] = post_without_content_length(api.port, "/api/session");
  check(elapsed_ms < 2000,
        "缺少 Content-Length 的 POST 应立即处理，实际耗时 " + std::to_string(elapsed_ms) + "ms");
  check(response_line.rfind("HTTP/1.1", 0) == 0,
        "缺少 Content-Length 的 POST 应返回 HTTP 响应");
  check(body.contains("api_version") && body.contains("capabilities") &&
            body["capabilities"].contains("features") &&
            body["capabilities"].contains("quotas"),
        "/api/health 应返回 API 版本与能力表");
  check_capability_file(client, api.port, body);
  check_version_negotiation(api.port);
  check_initial_backup_health(health, body, api.dir);
}

}  // namespace xiaotu::test_api
