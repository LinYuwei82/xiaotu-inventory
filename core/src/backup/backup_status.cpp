#include "backup_internal.h"

#include <chrono>
#include <fstream>
#include <system_error>

#include <nlohmann/json.hpp>

#include "xiaotu/platform.h"

namespace xiaotu::backup_detail {
namespace {

std::filesystem::path status_path(const std::filesystem::path& directory) {
  return directory / "backup-status.json";
}

void read_success(const nlohmann::json& body, BackupStatus& status) {
  if (body.contains("last_success") && body["last_success"].is_object()) {
    const auto& success = body["last_success"];
    status.last_success_at = success.value("at", "");
    status.last_success_file = success.value("file", "");
    status.last_success_bytes = success.value("bytes", std::uintmax_t{0});
  } else if (body.value("last_result", "") == "ok") {
    // 兼容旧格式：last_result/last_at 单字段。
    status.last_success_at = body.value("last_at", "");
    status.last_success_file =
        std::filesystem::path(body.value("last_path", "")).filename().string();
    status.last_success_bytes = body.value("last_bytes", std::uintmax_t{0});
  }
}

void read_failure(const nlohmann::json& body, BackupStatus& status) {
  if (body.contains("last_failure") && body["last_failure"].is_object()) {
    const auto& failure = body["last_failure"];
    status.last_failure_at = failure.value("at", "");
    status.last_failure_reason = failure.value("reason", "");
  } else if (body.value("last_result", "") == "failed") {
    status.last_failure_at = body.value("last_at", "");
    status.last_failure_reason = body.value("last_message", "");
  }
}

} // namespace

void write_status(const std::filesystem::path& directory, const BackupStatus& status) {
  std::error_code error;
  std::filesystem::create_directories(directory, error);
  if (error) {
    return;
  }
  nlohmann::json body;
  if (!status.last_success_at.empty()) {
    body["last_success"] = {
        {"at", status.last_success_at},
        {"file", std::filesystem::path(status.last_success_file).filename().string()},
        {"bytes", status.last_success_bytes}};
  } else {
    body["last_success"] = nullptr;
  }
  if (!status.last_failure_at.empty()) {
    body["last_failure"] = {{"at", status.last_failure_at}, {"reason", status.last_failure_reason}};
  } else {
    body["last_failure"] = nullptr;
  }
  body["schema_version"] = status.schema_version;
  body["updated_at"] = now_text();

  const std::filesystem::path target = status_path(directory);
  const std::filesystem::path temp = target.string() + ".tmp";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    if (!out) {
      return;
    }
    out << body.dump(2) << "\n";
  }
  std::filesystem::rename(temp, target, error);
  if (error) {
    // Windows 不允许 rename 覆盖已存在的文件，退化为先删后改名。
    std::filesystem::remove(target, error);
    error.clear();
    std::filesystem::rename(temp, target, error);
    if (error) {
      std::filesystem::remove(temp, error);
    }
  }
}

BackupStatus read_status(const std::filesystem::path& directory) {
  BackupStatus status;
  std::ifstream in(status_path(directory), std::ios::binary);
  if (!in) {
    return status;
  }
  try {
    nlohmann::json body;
    in >> body;
    read_success(body, status);
    read_failure(body, status);
    status.schema_version = body.value("schema_version", 0);
  } catch (...) {
    // 状态文件损坏时按「从未备份」处理，由每日任务重新生成。
  }
  return status;
}

BackupDirLock::BackupDirLock(const std::filesystem::path& directory)
    : path_(directory / ".backup.lock") {
  std::error_code error;
  std::filesystem::create_directories(directory, error);
  held_ = std::filesystem::create_directory(path_, error);
  if (!held_ && !error && stale()) {
    std::filesystem::remove_all(path_, error);
    error.clear();
    held_ = std::filesystem::create_directory(path_, error);
  }
}

BackupDirLock::~BackupDirLock() {
  if (held_) {
    std::error_code ignored;
    std::filesystem::remove_all(path_, ignored);
  }
}

bool BackupDirLock::stale() const {
  std::error_code error;
  const auto modified = std::filesystem::last_write_time(path_, error);
  if (error) {
    return false;
  }
  return std::filesystem::file_time_type::clock::now() - modified > std::chrono::hours(2);
}

} // namespace xiaotu::backup_detail
