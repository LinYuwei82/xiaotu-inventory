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

void fill_update_status_availability(nlohmann::json& body, const UpdateCheckResult& result) {
  body["update_available"] = result.manifest_ok && result.decision.update_available;
  // 强制标记可能来自清单 mandatory，也可能来自服务端 min_supported_version；
  // 与 latest.mandatory（仅清单字段）分开，界面以这个为准。
  body["mandatory"] = result.manifest_ok && result.decision.mandatory;
  body["mandatory_reason"] = result.manifest_ok && !result.decision.reason.empty()
                                 ? nlohmann::json(result.decision.reason)
                                 : nlohmann::json(nullptr);
  body["rollout_reason"] = result.manifest_ok && !result.decision.rollout_reason.empty()
                               ? nlohmann::json(result.decision.rollout_reason)
                               : nlohmann::json(nullptr);
  body["rollout_bucket"] = result.manifest_ok && result.decision.rollout_bucket >= 0
                               ? nlohmann::json(result.decision.rollout_bucket)
                               : nlohmann::json(nullptr);
  body["rollout_percent"] = result.manifest_ok ? result.decision.rollout_percent : 0;
}

nlohmann::json update_status_body(const ServerInfo& info, Services& services,
                                  const UpdateQuery& query, const UpdateCheckResult& result,
                                  nlohmann::json download) {
  nlohmann::json body;
  body["ok"] = true;
  body["configured"] = result.configured;
  // 清单来源与回退提示：network=本次刚拉取，cache=本地缓存（可能是网络失败后的回退），
  // file=部署侧同步的本地清单。
  body["manifest_source"] = result.manifest_source.empty()
                                ? nlohmann::json(nullptr)
                                : nlohmann::json(result.manifest_source);
  body["manifest_stale"] = result.manifest_stale;
  body["manifest_warning"] = result.manifest_warning.empty()
                                 ? nlohmann::json(nullptr)
                                 : nlohmann::json(result.manifest_warning);
  // 后台策略只读展示：由 config.toml 的 [update] 段决定，运行中不提供切换。
  body["auto_check"] = info.update_auto_check;
  body["prefetch"] = info.update_prefetch;
  body["install_id"] = query.install_id;
  body["current"] = {{"version", info.version},
                     {"build", current_build_number()},
                     {"schema_version", services.db.schema_version()},
                     {"platform", query.platform}};
  fill_update_status_availability(body, result);
  body["min_supported_version"] = info.update_min_supported_version.empty()
                                      ? nlohmann::json(nullptr)
                                      : nlohmann::json(info.update_min_supported_version);
  if (result.manifest_ok) {
    body["up_to_date"] = result.decision.code == "NO_UPDATE";
    body["code"] = result.decision.code;
    body["error"] = nullptr;
  } else {
    body["up_to_date"] = nullptr;
    body["code"] = result.error_code;
    body["error"] = {{"code", result.error_code}, {"message", result.error_message}};
  }
  if (result.manifest_ok && result.decision.update_available) {
    body["latest"] = {{"version", result.manifest.version},
                      {"build", result.manifest.build},
                      {"published_at", result.manifest.published_at},
                      {"release_notes_url", result.manifest.release_notes_url},
                      {"size", result.manifest.size},
                      {"sha256", result.manifest.sha256},
                      {"mandatory", result.manifest.mandatory}};
  } else {
    body["latest"] = nullptr;
  }
  body["download"] = std::move(download);
  return body;
}

}  // namespace

void HttpServer::register_update_status_route() {
  server_->Get("/api/update/status",
               guard("setting.read", [this](const httplib::Request&, httplib::Response& res) {
                 const UpdateQuery query = self_update_query();
                 const UpdateCheckResult result = check_for_update(
                     update_settings(), query, static_cast<std::int64_t>(std::time(nullptr)));
                 nlohmann::json download;
                 {
                   std::lock_guard<std::mutex> lock(update_job_mutex_);
                   download = {
                       {"state", update_job_state_},
                       {"file", update_job_file_.empty() ? nlohmann::json(nullptr)
                                                         : nlohmann::json(update_job_file_)},
                       {"bytes", update_job_bytes_},
                       {"code", update_job_code_.empty() ? nlohmann::json(nullptr)
                                                         : nlohmann::json(update_job_code_)},
                       {"message", update_job_message_.empty()
                                       ? nlohmann::json(nullptr)
                                       : nlohmann::json(update_job_message_)},
                       {"at", update_job_at_.empty() ? nlohmann::json(nullptr)
                                                     : nlohmann::json(update_job_at_)}};
                 }
                 json_ok(res, update_status_body(info_, services_, query, result,
                                                 std::move(download)));
               }));
}

}  // namespace xiaotu
