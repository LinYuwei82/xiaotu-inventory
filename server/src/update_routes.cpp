#include <httplib.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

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

}  // namespace

void HttpServer::register_update_routes() {
  // 更新检查：免登录，只读；不采集匿名统计。清单由部署侧同步到本地文件，
  // 服务端不在此处发起 HTTPS 请求（见 docs/更新模块技术方案.md 第 5 节）。
  server_->Get("/api/update/check", [this](const httplib::Request& req, httplib::Response& res) {
    auto int_param = [&req](const char* name, std::int64_t fallback) -> std::int64_t {
      const std::string raw = req.get_param_value(name);
      if (raw.empty()) {
        return fallback;
      }
      try {
        return std::stoll(raw);
      } catch (const std::exception&) {
        return -1;
      }
    };
    UpdateQuery query;
    query.version = req.get_param_value("current_version");
    query.build = int_param("build", -1);
    query.channel = req.get_param_value("channel");
    query.platform = req.get_param_value("platform");
    query.schema_version = static_cast<int>(int_param("schema_version", -1));
    query.api_version = static_cast<int>(int_param("api_version", 0));
    query.os_version = req.get_param_value("os_version");
    query.install_id = req.get_param_value("install_id");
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
        // 未配置更新源不是错误：返回“无更新”，客户端按正常节奏重试。
        res.body = nlohmann::json{{"ok", true},
                                  {"update_available", false},
                                  {"code", "UPDATE_NOT_CONFIGURED"},
                                  {"configured", false},
                                  {"message", result.error_message},
                                  {"latest", nullptr}}
                       .dump();
        res.status = 200;
      }
      return;
    }

    nlohmann::json body;
    body["update_available"] = result.decision.update_available;
    body["mandatory"] = result.decision.mandatory;
    body["code"] = result.decision.code;
    body["mandatory_reason"] =
        result.decision.reason.empty() ? nlohmann::json(nullptr) : nlohmann::json(result.decision.reason);
    body["min_supported_version"] = info_.update_min_supported_version.empty()
                                        ? nlohmann::json(nullptr)
                                        : nlohmann::json(info_.update_min_supported_version);
    body["check_after_seconds"] = 86400;
    body["server_version"] = info_.version;
    body["api_version"] = current_api_version();
    if (result.decision.intermediate_required) {
      body["intermediate"] = {{"version", result.decision.intermediate.version},
                              {"build", result.decision.intermediate.build},
                              {"schema", result.decision.intermediate.schema}};
    } else {
      body["intermediate"] = nullptr;
    }
    if (result.decision.update_available) {
      body["latest"] = {{"version", result.manifest.version},
                        {"build", result.manifest.build},
                        {"url", result.manifest.url},
                        {"sha256", result.manifest.sha256},
                        {"size", result.manifest.size},
                        {"published_at", result.manifest.published_at},
                        {"release_notes_url", result.manifest.release_notes_url},
                        {"mandatory", result.manifest.mandatory},
                        {"mandatory_deadline", result.manifest.mandatory_deadline.empty()
                                                   ? nlohmann::json(nullptr)
                                                   : nlohmann::json(result.manifest.mandatory_deadline)}};
    } else {
      body["latest"] = nullptr;
    }
    json_ok(res, body);
  });

  // 更新状态：设置页用。版本、schema 与平台全部由服务端自身给出，
  // 前端只展示「当前版本 / 最新版本 / 发布日期 / 是否已是最新 / 失败原因」。
  server_->Get("/api/update/status",
               guard("setting.read", [this](const httplib::Request&, httplib::Response& res) {
                 const UpdateQuery query = self_update_query();
                 const UpdateCheckResult result = check_for_update(
                     update_settings(), query, static_cast<std::int64_t>(std::time(nullptr)));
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
                 body["auto_check"] = info_.update_auto_check;
                 body["prefetch"] = info_.update_prefetch;
                 // 现场排障用：显示当前实际生效的更新引擎（relayup / legacy）。
                 body["engine"] = info_.update_engine;
                 body["current"] = {{"version", info_.version},
                                    {"build", current_build_number()},
                                    {"schema_version", services_.db.schema_version()},
                                    {"platform", query.platform}};
                 body["update_available"] = result.manifest_ok && result.decision.update_available;
                 // 强制标记可能来自清单 mandatory，也可能来自服务端 min_supported_version；
                 // 与 latest.mandatory（仅清单字段）分开，界面以这个为准。
                 body["mandatory"] = result.manifest_ok && result.decision.mandatory;
                 body["mandatory_reason"] = result.manifest_ok && !result.decision.reason.empty()
                                                ? nlohmann::json(result.decision.reason)
                                                : nlohmann::json(nullptr);
                 body["min_supported_version"] = info_.update_min_supported_version.empty()
                                                     ? nlohmann::json(nullptr)
                                                     : nlohmann::json(info_.update_min_supported_version);
                 if (result.manifest_ok) {
                   body["up_to_date"] = result.decision.code == "NO_UPDATE";
                   body["code"] = result.decision.code;
                   body["error"] = nullptr;
                 } else {
                   body["up_to_date"] = nullptr;
                   body["code"] = result.error_code;
                   body["error"] = {{"code", result.error_code},
                                     {"message", result.error_message}};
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
                 {
                   std::lock_guard<std::mutex> lock(update_job_mutex_);
                   body["download"] = {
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
                 json_ok(res, body);
               }));

  // 下载安装包：后台执行（大包会超过 15 秒写超时），下载完成后校验 sha256 与签名。
  // 校验失败不保留文件，原因写入日志与任务状态，前端轮询 /api/update/status 展示。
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

  // 取消后台下载：置位取消标志并唤醒退避等待；正在跑的 curl 会被终止，
  // 任务状态随后由下载线程改为 canceled，前端轮询 /api/update/status 获取结果。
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

  // 安装更新：必须显式 confirm。服务端复验安装包哈希与签名后，准备替换脚本、
  // 返回响应，然后优雅退出；脚本等进程退出后备份旧程序、覆盖新程序并按原参数重启。
  // 失败时脚本回滚旧程序，不留下无法启动的状态。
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

                  // 1.0.34 起默认 relayup；现场可在 config.toml 写
                  // [update] engine = "legacy" 退回旧替换脚本，无需重装。
                  RelayupConfig relayup_config;
                  std::string relayup_config_error;
                  bool relayup_mode = false;
                  if (info_.update_engine == "relayup") {
                    relayup_mode = relayup_load_config(
                        std::filesystem::path(info_.data_dir), current_executable_path(),
                        relayup_config, relayup_config_error);
                    if (!relayup_mode) {
                      std::string message =
                          relayup_config_error.empty()
                              ? "已启用 relayup，但更新器或签名配置不完整"
                              : relayup_config_error;
                      message +=
                          "；如需临时退回旧路径，请在 config.toml 设置 "
                          "[update] engine = \"legacy\" 后重启";
                      json_error(res, 503, "RELAYUP_UNAVAILABLE", message);
                      return;
                    }
                  }
                  if (relayup_mode) {
                    // 新进程按原参数重启（含 --server/--listen/--port/--data），
                    // 与 1.0.32 替换脚本使用同一份 launch_args。
                    if (info_.launch_args.size() > 1) {
                      relayup_config.relaunch_args.assign(info_.launch_args.begin() + 1,
                                                          info_.launch_args.end());
                    }
                    if (update_handoff_.exchange(true)) {
                      json_error(res, 409, "UPDATE_BUSY", "已有更新正在交接");
                      return;
                    }
                    const std::filesystem::path data_dir(info_.data_dir);
                    const std::filesystem::path backup_dir = services_.effective_backup_dir();
                    // 直接用原生路径拼接，避免 Windows 中文用户名下经过窄字符串转换。
                    std::filesystem::path wal_path(info_.database_path);
                    wal_path += "-wal";
                    bool draining = false;
                    bool intent_written = false;
                    const int from_build = static_cast<int>(current_build_number());
                    std::string prepare_detail;
                    RelayupUpdateOutcome outcome;
                    try {
                      outcome = relayup_run_update(
                          relayup_config,
                          [&](const std::string& version, int build, const std::string& update_id,
                              const std::filesystem::path& payload, bool archive,
                              std::string& prep_error) {
                            try {
                              // 审计写在 checkpoint/备份之前，保证它包含在更新前备份里。
                              services_.db.write([&](Conn& conn) {
                                audit_write(conn, "update_install", "system", 0, version,
                                            "relayup 自动替换: build " +
                                                std::to_string(from_build) + " -> " +
                                                std::to_string(build));
                              });
                            } catch (const std::exception& error) {
                              log_warn(std::string("更新安装审计写入失败: ") + error.what());
                            }
                            std::string drain_error;
                            const auto drain_started = std::chrono::steady_clock::now();
                            if (!begin_update_drain(std::chrono::seconds(30), drain_error)) {
                              prep_error = "停止接单失败：" + drain_error;
                              append_update_timeline(data_dir, "drain_timeout", prep_error);
                              return false;
                            }
                            draining = true;
                            const auto drain_ms =
                                std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::steady_clock::now() - drain_started)
                                    .count();
                            append_update_timeline(
                                data_dir, "drain_complete",
                                "inflight=" + std::to_string(inflight_requests()) +
                                    " elapsed_ms=" + std::to_string(drain_ms) +
                                    " timeout_ms=30000");
                            try {
                              const std::uintmax_t wal_before = file_size_or_zero(wal_path);
                              checkpoint_database(services_.db);
                              std::uintmax_t wal_after = file_size_or_zero(wal_path);
                              for (int attempt = 0; attempt < 10 && wal_after != 0; ++attempt) {
                                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                                checkpoint_database(services_.db);
                                wal_after = file_size_or_zero(wal_path);
                              }
                              append_update_timeline(
                                  data_dir, "checkpoint",
                                  "wal_before=" + std::to_string(wal_before) +
                                      " wal_after=" + std::to_string(wal_after));
                              if (wal_after != 0) {
                                throw AppError("UPDATE_CHECKPOINT_FAILED",
                                               "WAL 未在重试后清零，仍有 " +
                                                   std::to_string(wal_after) + " 字节");
                              }
                              const std::string tag = "pre-update-" +
                                                      std::to_string(from_build) + "-to-" +
                                                      std::to_string(build);
                              const BackupResult snapshot =
                                  backup_database(services_.db, backup_dir, tag);
                              prune_update_backups(backup_dir, relayup_config.keep_backups);
                              const std::string sha = file_sha256_hex(snapshot.path);
                              // P0 不购买 Windows 代码签名证书：清单 Ed25519 是唯一硬门槛，
                              // WinVerifyTrust 只记录不拒绝，结果写进意图标记与日志。
                              PlatformSignatureInfo signature;
                              if (archive) {
                                signature.state = "not_checked";
                                signature.detail = "archive payload，未采集文件签名";
                              } else {
                                signature = relayup_probe_platform_signature(payload);
                              }
                              UpdateIntentRecord intent;
                              intent.state = "prepared";
                              intent.from_build = from_build;
                              intent.to_build = build;
                              intent.from_version = info_.version;
                              intent.to_version = version;
                              intent.update_id = update_id;
                              intent.backup = path_to_utf8(snapshot.path);
                              intent.backup_sha256 = sha;
                              intent.schema_changed = true;
                              intent.platform_signed = signature.state == "signed";
                              intent.unsigned_artifact = signature.state != "signed";
                              intent.platform_signature_state = signature.state;
                              intent.platform_signature_status = signature.status;
                              intent.platform_signature_detail = signature.detail;
                              intent.started_at = update_timestamp_text();
                              std::string intent_error;
                              if (!write_update_intent(data_dir, intent, &intent_error)) {
                                throw AppError("UPDATE_INTENT_WRITE_FAILED", intent_error);
                              }
                              intent_written = true;
                              prepare_detail =
                                  "backup=" + path_to_utf8(snapshot.path) + " sha256=" + sha +
                                  " bytes=" + std::to_string(snapshot.bytes) +
                                  " platform_signature=" + signature.state +
                                  " winverifytrust=" + std::to_string(signature.status);
                              append_update_timeline(data_dir, "prepared", prepare_detail);
                              if (relayup_config.require_platform_signature) {
                                log_info("relayup: 严格模式要求平台签名，WinVerifyTrust=" +
                                         signature.state);
                              } else {
                                log_warn(
                                    "relayup: Windows 平台签名仅记录不拒绝 state=" +
                                    signature.state + " WinVerifyTrust=" +
                                    std::to_string(signature.status) +
                                    "（P0 不购买代码签名证书；清单 Ed25519 已校验）");
                              }
                              // 在调用 apply_and_relaunch 之前进入 applying：
                              // 即使旧进程在交接瞬间崩溃，回滚后的旧版本也会按
                              // applying + from_build 决定恢复数据库，而不是丢弃标记。
                              std::string state_error;
                              if (!update_intent_state(data_dir, "applying",
                                                       "relayup 交接准备完成", &state_error)) {
                                throw AppError("UPDATE_INTENT_STATE_FAILED", state_error);
                              }
                              return true;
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

                    if (!outcome.ok) {
                      update_handoff_.store(false);
                      if (draining) {
                        end_update_drain();
                      }
                      if (intent_written) {
                        remove_update_intent(data_dir);
                        append_update_timeline(data_dir, "intent_discarded",
                                               "apply 未完成，删除意图标记");
                      }
                      int status = 500;
                      if (outcome.code == "NO_UPDATE") {
                        status = 409;
                      } else if (outcome.code == "RELAYUP_STAGE_FAILED" ||
                                 outcome.code == "RELAYUP_CHECK_FAILED") {
                        status = 502;
                      }
                      json_error(res, status, outcome.code, outcome.message);
                      return;
                    }

                    std::string state_error;
                    if (!update_intent_state(
                            data_dir, "applying",
                            "relayup updater_pid=" + std::to_string(outcome.updater_pid),
                            &state_error)) {
                      log_warn("更新意图状态写入失败：" + state_error);
                    }
                    append_update_timeline(
                        data_dir, "applying",
                        "from=" + std::to_string(from_build) + " to=" +
                            std::to_string(outcome.build) +
                            " updater_pid=" + std::to_string(outcome.updater_pid) + " " +
                            prepare_detail);
                    json_ok(res,
                            nlohmann::json{{"ok", true},
                                           {"mode", "relayup"},
                                           {"restarting", true},
                                           {"version", outcome.version},
                                           {"build", outcome.build},
                                           {"updater_pid", outcome.updater_pid},
                                           {"message", "relayup 已接管安装，服务即将重启"}});
                    log_info("relayup 已接管安装：to=" + outcome.version + " build=" +
                             std::to_string(outcome.build) + " updater_pid=" +
                             std::to_string(outcome.updater_pid));
                    // 先让响应写出，再关闭监听；更新器等待本进程退出后替换并重启。
                    if (!shutdown_started_.exchange(true)) {
                      shutdown_thread_ = std::thread([this] {
                        std::this_thread::sleep_for(std::chrono::milliseconds(800));
                        server_->stop();
                      });
                    }
                    return;
                  }

                  const UpdateSettings settings = update_settings();
                  const UpdateCheckResult result = check_for_update(
                      settings, self_update_query(), static_cast<std::int64_t>(std::time(nullptr)));
                  if (!result.manifest_ok) {
                    json_error(res, result.configured ? 503 : 400, result.error_code,
                               result.error_message);
                    return;
                  }
                  if (!result.decision.update_available) {
                    json_error(res, 409, "NO_UPDATE_AVAILABLE", "当前已是最新版本");
                    return;
                  }
                  const std::filesystem::path package =
                      update_package_path(update_download_dir(), result.manifest);
                  // 解包/复验后准备替换：真正的替换由脚本在本进程退出后完成，
                  // 避免覆盖正在运行的二进制；失败时不改动当前程序。
                  const std::filesystem::path staging =
                      update_download_dir() /
                      ("staging-" + result.manifest.version + "-" +
                       std::to_string(result.manifest.build));
                  const std::filesystem::path executable = current_executable_path();
                  const UpdatePackageResult staged = stage_update_package(
                      settings, result.manifest_path, package, staging, executable);
                  if (!staged.ok) {
                    int status = 500;
                    if (staged.error_code == "UPDATE_PACKAGE_MISSING" ||
                        staged.error_code == "UPDATE_PACKAGE_PAYLOAD_MISSING" ||
                        staged.error_code == "UPDATE_PACKAGE_UNSUPPORTED" ||
                        staged.error_code == "UPDATE_EXTRACT_FAILED" ||
                        staged.error_code == "UPDATE_SIGNATURE_INVALID") {
                      status = 409;
                    } else if (staged.error_code == "UPDATE_UNVERIFIED" ||
                               staged.error_code == "UPDATE_VERIFY_UNAVAILABLE") {
                      status = 503;
                    }
                    json_error(res, status, staged.error_code, staged.error_message);
                    return;
                  }
                  UpdateApplyOptions options;
                  options.executable = executable;
                  if (info_.launch_args.size() > 1) {
                    options.args.assign(info_.launch_args.begin() + 1, info_.launch_args.end());
                  }
                  std::error_code cwd_error;
                  options.working_dir = std::filesystem::current_path(cwd_error);
                  if (cwd_error) {
                    options.working_dir = executable.parent_path();
                  }
                  options.log_file = staging / "update-apply.log";
                  const UpdatePackageResult scheduled =
                      schedule_update_replace(staged.path, options, staging);
                  if (!scheduled.ok) {
                    json_error(res, 500, scheduled.error_code, scheduled.error_message);
                    return;
                  }
                  try {
                    services_.db.write([&](Conn& conn) {
                      audit_write(conn, "update_install", "system", 0, result.manifest.version,
                                  "自动替换: " + package.filename().string());
                    });
                  } catch (const std::exception& error) {
                    log_warn(std::string("更新安装审计写入失败: ") + error.what());
                  }
                  json_ok(res, nlohmann::json{{"ok", true},
                                              {"mode", scheduled.mode},
                                              {"restarting", true},
                                              {"file", package.filename().string()},
                                              {"message", scheduled.error_message}});
                  // 先让响应写出，再停止监听：主循环退出后替换脚本接管。
                  // 置维护态，避免退出前的几百毫秒里再接受新的写请求。
                  maintenance_ = true;
                  if (!shutdown_started_.exchange(true)) {
                    shutdown_thread_ = std::thread([this] {
                      std::this_thread::sleep_for(std::chrono::milliseconds(800));
                      server_->stop();
                    });
                  }
                }));
}

}  // namespace xiaotu
