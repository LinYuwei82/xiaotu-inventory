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
std::uintmax_t file_size_or_zero(const std::filesystem::path& path) {
  std::error_code error;
  const auto size = std::filesystem::file_size(path, error);
  return error ? 0 : size;
}

// 错误码按原因分型：构建缺能力修构建，安装包缺文件修安装包。
const char* relayup_error_code(RelayupConfigError error) {
  switch (error) {
    case RelayupConfigError::not_compiled:
      return "RELAYUP_NOT_COMPILED";
    case RelayupConfigError::executable_unknown:
      return "RELAYUP_EXECUTABLE_UNKNOWN";
    case RelayupConfigError::key_missing:
      return "RELAYUP_KEY_MISSING";
    case RelayupConfigError::updater_missing:
      return "RELAYUP_UPDATER_MISSING";
    case RelayupConfigError::none:
      break;
  }
  return "RELAYUP_UNAVAILABLE";
}

void respond_relayup_config_error(httplib::Response& res, RelayupConfigError error,
                                  const std::string& detail) {
  const std::string message =
      detail.empty() ? "更新器或签名配置不完整" : detail;
  json_error(res, 503, relayup_error_code(error), message);
}

bool load_relayup_for_update(const ServerInfo& info, RelayupConfig& config,
                             httplib::Response& res) {
  std::string config_error;
  RelayupConfigError error = RelayupConfigError::none;
  if (!relayup_load_config(std::filesystem::path(info.data_dir), current_executable_path(),
                           config, config_error, error)) {
    respond_relayup_config_error(res, error, config_error);
    return false;
  }
  // 新进程按原参数重启（含 --server/--listen/--port/--data）。
  if (info.launch_args.size() > 1) {
    config.relaunch_args.assign(info.launch_args.begin() + 1, info.launch_args.end());
  }
  return true;
}

int relayup_failure_status(const std::string& code) {
  if (code == "NO_UPDATE") {
    return 409;
  }
  if (code == "RELAYUP_STAGE_FAILED" || code == "RELAYUP_CHECK_FAILED") {
    return 502;
  }
  return 500;
}

RelayupUpdateOutcome execute_relayup_update(const RelayupConfig& config,
                                            const std::filesystem::path& data_dir,
                                            const RelayupPrepare& prepare) {
  RelayupUpdateOutcome outcome;
  try {
    outcome = relayup_run_update(
        config,
        [&](const std::string& version, int build, const std::string& update_id,
            const std::filesystem::path& payload, bool archive, std::string& prep_error) {
          try {
            return prepare(version, build, update_id, payload, archive, prep_error);
          } catch (const std::exception& error) {
            prep_error = std::string("更新准备失败：") + error.what();
            append_update_timeline(data_dir, "prepare_failed", prep_error);
            return false;
          }
        });
  } catch (const std::exception& error) {
    outcome.code = "RELAYUP_EXCEPTION";
    outcome.message = std::string("relayup 更新异常：") + error.what();
  }
  return outcome;
}

void respond_relayup_failure(httplib::Response& res, HttpServer& server,
                             const RelayupUpdateOutcome& outcome, bool draining,
                             bool intent_written, const std::filesystem::path& data_dir) {
  if (draining) {
    server.end_update_drain();
  }
  if (intent_written) {
    remove_update_intent(data_dir);
    append_update_timeline(data_dir, "intent_discarded", "apply 未完成，删除意图标记");
  }
  json_error(res, relayup_failure_status(outcome.code), outcome.code, outcome.message);
}

nlohmann::json update_install_ok_json(const RelayupUpdateOutcome& outcome) {
  return nlohmann::json{{"ok", true},
                        {"mode", "relayup"},
                        {"restarting", true},
                        {"version", outcome.version},
                        {"build", outcome.build},
                        {"updater_pid", outcome.updater_pid},
                        {"message", "relayup 已接管安装，服务即将重启"}};
}

void finish_relayup_update(httplib::Response& res, const std::filesystem::path& data_dir,
                           const RelayupUpdateOutcome& outcome, int from_build,
                           const std::string& prepare_detail) {
  std::string state_error;
  if (!update_intent_state(data_dir, "applying",
                           "relayup updater_pid=" + std::to_string(outcome.updater_pid),
                           &state_error)) {
    log_warn("更新意图状态写入失败：" + state_error);
  }
  append_update_timeline(data_dir, "applying",
                         "from=" + std::to_string(from_build) + " to=" +
                             std::to_string(outcome.build) +
                             " updater_pid=" + std::to_string(outcome.updater_pid) + " " +
                             prepare_detail);
  json_ok(res, update_install_ok_json(outcome));
  log_info("relayup 已接管安装：to=" + outcome.version + " build=" +
           std::to_string(outcome.build) + " updater_pid=" +
           std::to_string(outcome.updater_pid));
}

void shutdown_after_update(std::atomic<bool>& shutdown_started, std::thread& shutdown_thread,
                           httplib::Server* server) {
  if (shutdown_started.exchange(true)) {
    return;
  }
  shutdown_thread = std::thread([server] {
    std::this_thread::sleep_for(std::chrono::milliseconds(800));
    server->stop();
  });
}

}  // namespace

void HttpServer::register_update_install_route() {
  server_->Post("/api/update/install",
                guard("setting.write", [this](const httplib::Request& req,
                                              httplib::Response& res) {
                  if (current_context().role != "admin") {
                    json_error(res, 403, "FORBIDDEN", "仅管理员可安装更新");
                    return;
                  }
                  const nlohmann::json body = json_body(req);
                  if (!body.value("confirm", false)) {
                    json_error(res, 400, "UPDATE_CONFIRM_REQUIRED", "安装更新需要二次确认");
                    return;
                  }

                  // 服务端更新固定走 relayup。停服、WAL checkpoint 与更新前备份
                  // 是 relayup 依赖的交接契约，必须先于 apply_and_relaunch 完成。
                  RelayupConfig relayup_config;
                  if (!load_relayup_for_update(info_, relayup_config, res)) {
                    return;
                  }
                  if (update_handoff_.exchange(true)) {
                    json_error(res, 409, "UPDATE_BUSY", "已有更新正在交接");
                    return;
                  }
                  const std::filesystem::path data_dir(info_.data_dir);
                  bool draining = false;
                  bool intent_written = false;
                  const int from_build = static_cast<int>(current_build_number());
                  std::string prepare_detail;
                  const RelayupUpdateOutcome outcome = execute_relayup_update(
                      relayup_config, data_dir,
                      [&](const std::string& version, int build, const std::string& update_id,
                          const std::filesystem::path& payload, bool archive,
                          std::string& prep_error) {
                        return prepare_update_handoff(
                            version, build, update_id, payload, archive,
                            relayup_config.keep_backups,
                            relayup_config.require_platform_signature, prep_error, draining,
                            intent_written, prepare_detail);
                      });

                  if (!outcome.ok) {
                    update_handoff_.store(false);
                    respond_relayup_failure(res, *this, outcome, draining, intent_written,
                                            data_dir);
                    return;
                  }
                  finish_relayup_update(res, data_dir, outcome, from_build, prepare_detail);
                  // 先让响应写出，再关闭监听；更新器等待本进程退出后替换并重启。
                  shutdown_after_update(shutdown_started_, shutdown_thread_, server_.get());
                }));
}

}  // namespace xiaotu
