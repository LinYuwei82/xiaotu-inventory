#include "xiaotu/http_server.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>
#include <thread>

#include "xiaotu/audit.h"
#include "xiaotu/backup.h"
#include "xiaotu/context.h"
#include "xiaotu/error.h"
#include "xiaotu/log.h"
#include "xiaotu/platform.h"
#include "xiaotu/relayup_bridge.h"
#include "xiaotu/services.h"
#include "xiaotu/update_install.h"
#include "xiaotu/update_intent.h"

namespace xiaotu {
namespace {

std::uintmax_t file_size_or_zero(const std::filesystem::path& path) {
  std::error_code error;
  const auto size = std::filesystem::file_size(path, error);
  return error ? 0 : size;
}

// 审计写在 checkpoint/备份之前，保证它包含在更新前备份里。
void write_install_audit(Services& services, const std::string& version, int from_build,
                         int to_build) {
  try {
    services.db.write([&](Conn& conn) {
      audit_write(conn, "update_install", "system", 0, version,
                  "relayup 自动替换: build " + std::to_string(from_build) + " -> " +
                      std::to_string(to_build));
    });
  } catch (const std::exception& error) {
    log_warn(std::string("更新安装审计写入失败: ") + error.what());
  }
}

void log_drain_complete(const std::filesystem::path& data_dir,
                        std::chrono::steady_clock::time_point started, int inflight) {
  const auto drain_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now() - started)
          .count();
  append_update_timeline(data_dir, "drain_complete",
                         "inflight=" + std::to_string(inflight) +
                             " elapsed_ms=" + std::to_string(drain_ms) +
                             " timeout_ms=30000");
}

void checkpoint_and_log(Db& db, const std::filesystem::path& wal_path,
                        const std::filesystem::path& data_dir) {
  const std::uintmax_t wal_before = file_size_or_zero(wal_path);
  checkpoint_database(db);
  std::uintmax_t wal_after = file_size_or_zero(wal_path);
  for (int attempt = 0; attempt < 10 && wal_after != 0; ++attempt) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    checkpoint_database(db);
    wal_after = file_size_or_zero(wal_path);
  }
  append_update_timeline(data_dir, "checkpoint",
                         "wal_before=" + std::to_string(wal_before) +
                             " wal_after=" + std::to_string(wal_after));
  if (wal_after != 0) {
    throw AppError("UPDATE_CHECKPOINT_FAILED",
                   "WAL 未在重试后清零，仍有 " + std::to_string(wal_after) + " 字节");
  }
}

// P0 不购买 Windows 代码签名证书：清单 Ed25519 是唯一硬门槛，
// WinVerifyTrust 只记录不拒绝，结果写进意图标记与日志。
PlatformSignatureInfo probe_signature(const std::filesystem::path& payload, bool archive) {
  if (archive) {
    PlatformSignatureInfo signature;
    signature.state = "not_checked";
    signature.detail = "archive payload，未采集文件签名";
    return signature;
  }
  return relayup_probe_platform_signature(payload);
}

UpdateIntentRecord build_intent(const std::string& version, int from_build, int to_build,
                                const std::string& update_id, const BackupResult& snapshot,
                                const std::string& sha, const PlatformSignatureInfo& signature,
                                const std::string& from_version) {
  UpdateIntentRecord intent;
  intent.state = "prepared";
  intent.from_build = from_build;
  intent.to_build = to_build;
  intent.from_version = from_version;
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
  return intent;
}

void log_signature_result(bool require_platform_signature,
                          const PlatformSignatureInfo& signature) {
  if (require_platform_signature) {
    log_info("relayup: 严格模式要求平台签名，WinVerifyTrust=" + signature.state);
    return;
  }
  log_warn(
      "relayup: Windows 平台签名仅记录不拒绝 state=" +
      signature.state + " WinVerifyTrust=" +
      std::to_string(signature.status) +
      "（P0 不购买代码签名证书；清单 Ed25519 已校验）");
}

}  // namespace

bool HttpServer::prepare_update_handoff(
    const std::string& version, int build, const std::string& update_id,
    const std::filesystem::path& payload, bool archive, int keep_backups,
    bool require_platform_signature, std::string& prep_error, bool& draining,
    bool& intent_written, std::string& prepare_detail) {
  const std::filesystem::path data_dir(info_.data_dir);
  const std::filesystem::path backup_dir = services_.effective_backup_dir();
  std::filesystem::path wal_path(info_.database_path);
  wal_path += "-wal";
  const int from_build = static_cast<int>(current_build_number());
  write_install_audit(services_, version, from_build, build);

  std::string drain_error;
  const auto drain_started = std::chrono::steady_clock::now();
  if (!begin_update_drain(std::chrono::seconds(30), drain_error)) {
    prep_error = "停止接单失败：" + drain_error;
    append_update_timeline(data_dir, "drain_timeout", prep_error);
    return false;
  }
  draining = true;
  log_drain_complete(data_dir, drain_started, inflight_requests());

  try {
    checkpoint_and_log(services_.db, wal_path, data_dir);
    const std::string tag = "pre-update-" +
                            std::to_string(from_build) + "-to-" +
                            std::to_string(build);
    const BackupResult snapshot =
        backup_database(services_.db, backup_dir, tag);
    prune_update_backups(backup_dir, keep_backups);
    const std::string sha = file_sha256_hex(snapshot.path);
    const PlatformSignatureInfo signature = probe_signature(payload, archive);
    const UpdateIntentRecord intent =
        build_intent(version, from_build, build, update_id, snapshot, sha, signature,
                     info_.version);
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
    log_signature_result(require_platform_signature, signature);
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
}

}  // namespace xiaotu
