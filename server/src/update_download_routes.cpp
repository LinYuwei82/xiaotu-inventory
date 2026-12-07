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

void HttpServer::register_update_cancel_route() {
  server_->Post("/api/update/download/cancel",
                guard("setting.write", [this](const httplib::Request&, httplib::Response& res) {
                  if (current_context().role != "admin") {
                    json_error(res, 403, "FORBIDDEN", "仅管理员可取消下载更新");
                    return;
                  }
                  bool running = false;
                  {
                    std::lock_guard<std::mutex> lock(update_job_mutex_);
                    running = update_job_state_ == "running";
                    if (running) {
                      update_job_cancel_ = true;
                    }
                  }
                  if (!running) {
                    json_error(res, 409, "UPDATE_NOT_DOWNLOADING", "当前没有正在进行的下载");
                    return;
                  }
                  update_job_cv_.notify_all();
                  json_ok(res, nlohmann::json{{"ok", true}, {"state", "canceling"}});
                }));
}

void HttpServer::register_update_download_route() {
  server_->Post("/api/update/download",
                guard("setting.write", [this](const httplib::Request&, httplib::Response& res) {
                  if (current_context().role != "admin") {
                    json_error(res, 403, "FORBIDDEN", "仅管理员可下载更新");
                    return;
                  }
                  const UpdateSettings settings = update_settings();
                  const UpdateCheckResult result = check_for_update(
                      settings, self_update_query(), static_cast<std::int64_t>(std::time(nullptr)));
                  if (!result.configured) {
                    json_error(res, 400, "UPDATE_NOT_CONFIGURED", result.error_message);
                    return;
                  }
                  if (!result.manifest_ok) {
                    json_error(res, 503, result.error_code, result.error_message);
                    return;
                  }
                  if (!result.decision.update_available) {
                    json_error(res, 409, "NO_UPDATE_AVAILABLE", "当前已是最新版本，无需下载");
                    return;
                  }
                  const std::string manifest_file = result.manifest_path;
                  const UpdateManifest manifest = result.manifest;
                  if (!start_update_download(settings, manifest_file, manifest, false)) {
                    json_error(res, 409, "UPDATE_BUSY", "已有更新包正在下载");
                    return;
                  }
                  json_ok(res, nlohmann::json{{"ok", true},
                                              {"state", "running"},
                                              {"version", manifest.version},
                                              {"build", manifest.build}});
                }));
}

}  // namespace xiaotu
