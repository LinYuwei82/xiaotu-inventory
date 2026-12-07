#include <chrono>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>

#include "xiaotu/audit.h"
#include "xiaotu/backup.h"
#include "xiaotu/context.h"
#include "xiaotu/error.h"
#include "xiaotu/http_guard.h"
#include "xiaotu/http_json.h"
#include "xiaotu/http_server.h"
#include "xiaotu/log.h"
#include "xiaotu/migrations.h"
#include "xiaotu/platform.h"
#include "xiaotu/relayup_bridge.h"
#include "xiaotu/services.h"
#include "xiaotu/update.h"
#include "xiaotu/update_install.h"
#include "xiaotu/update_intent.h"
#include "xiaotu/update_service.h"

namespace xiaotu {
namespace {

std::int64_t update_int_param(const httplib::Request& req, const char* name,
                              std::int64_t fallback) {
  const std::string raw = req.get_param_value(name);
  if (raw.empty()) {
    return fallback;
  }
  try {
    return std::stoll(raw);
  } catch (const std::exception&) {
    return -1;
  }
}

void fill_update_query(const httplib::Request& req, UpdateQuery& query) {
  query.version = req.get_param_value("current_version");
  query.build = update_int_param(req, "build", -1);
  query.channel = req.get_param_value("channel");
  query.platform = req.get_param_value("platform");
  query.schema_version = static_cast<int>(update_int_param(req, "schema_version", -1));
  query.api_version = static_cast<int>(update_int_param(req, "api_version", 0));
  query.os_version = req.get_param_value("os_version");
  query.install_id = req.get_param_value("install_id");
}

nlohmann::json update_latest_json(const UpdateManifest& manifest) {
  return {{"version", manifest.version},
          {"build", manifest.build},
          {"url", manifest.url},
          {"sha256", manifest.sha256},
          {"size", manifest.size},
          {"published_at", manifest.published_at},
          {"release_notes_url", manifest.release_notes_url},
          {"mandatory", manifest.mandatory},
          {"mandatory_deadline", manifest.mandatory_deadline.empty()
                                     ? nlohmann::json(nullptr)
                                     : nlohmann::json(manifest.mandatory_deadline)}};
}

nlohmann::json update_not_configured_json(const UpdateCheckResult& result) {
  // 未配置更新源不是错误：返回“无更新”，客户端按正常节奏重试。
  return nlohmann::json{{"ok", true},
                        {"update_available", false},
                        {"code", "UPDATE_NOT_CONFIGURED"},
                        {"configured", false},
                        {"message", result.error_message},
                        {"latest", nullptr}};
}

nlohmann::json update_check_body(const ServerInfo& info, const UpdateCheckResult& result) {
  nlohmann::json body;
  body["update_available"] = result.decision.update_available;
  body["mandatory"] = result.decision.mandatory;
  body["code"] = result.decision.code;
  body["mandatory_reason"] =
      result.decision.reason.empty() ? nlohmann::json(nullptr) : nlohmann::json(result.decision.reason);
  body["min_supported_version"] = info.update_min_supported_version.empty()
                                      ? nlohmann::json(nullptr)
                                      : nlohmann::json(info.update_min_supported_version);
  body["check_after_seconds"] = 86400;
  body["server_version"] = info.version;
  body["api_version"] = current_api_version();
  // 灰度命中可观测：客户端与日志可用同一组字段核对「为什么升级」。
  body["rollout_reason"] = result.decision.rollout_reason.empty()
                               ? nlohmann::json(nullptr)
                               : nlohmann::json(result.decision.rollout_reason);
  body["rollout_bucket"] = result.decision.rollout_bucket >= 0
                               ? nlohmann::json(result.decision.rollout_bucket)
                               : nlohmann::json(nullptr);
  body["rollout_percent"] = result.decision.rollout_percent;
  if (result.decision.intermediate_required) {
    body["intermediate"] = {{"version", result.decision.intermediate.version},
                            {"build", result.decision.intermediate.build},
                            {"schema", result.decision.intermediate.schema}};
  } else {
    body["intermediate"] = nullptr;
  }
  body["latest"] = result.decision.update_available ? update_latest_json(result.manifest)
                                                    : nlohmann::json(nullptr);
  return body;
}

}  // namespace

void HttpServer::register_update_check_route() {
  server_->Get("/api/update/check", [this](const httplib::Request& req, httplib::Response& res) {
    UpdateQuery query;
    fill_update_query(req, query);
    if (query.version.empty() || query.build <= 0 || query.schema_version <= 0 ||
        query.channel.empty() || query.platform.empty()) {
      json_error(res, 400, "UPDATE_QUERY_INVALID",
                 "需要 current_version、build、channel、platform、schema_version");
      return;
    }

    const UpdateSettings settings = update_settings();
    const UpdateCheckResult result =
        check_for_update(settings, query, static_cast<std::int64_t>(std::time(nullptr)));
    if (!result.manifest_ok) {
      json_error(res, result.configured ? 503 : 200, result.error_code, result.error_message);
      if (!result.configured) {
        res.body = update_not_configured_json(result).dump();
        res.status = 200;
      }
      return;
    }
    json_ok(res, update_check_body(info_, result));
  });
}

}  // namespace xiaotu
