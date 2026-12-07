#include "backup_internal.h"

#include <algorithm>
#include <system_error>

#include "xiaotu/error.h"
#include "xiaotu/log.h"
#include "xiaotu/migrations.h"
#include "xiaotu/platform.h"

namespace xiaotu {
namespace {

std::string today_stamp() {
  std::string text = today_text(); // YYYY-MM-DD
  text.erase(std::remove(text.begin(), text.end(), '-'), text.end());
  return text;
}

std::filesystem::path service_directory(const std::filesystem::path& data_dir,
                                        const std::filesystem::path& backup_dir) {
  return backup_dir.empty() ? data_dir / "backups" : backup_dir;
}

void update_success_status(const std::filesystem::path& directory, const BackupResult& result,
                           int schema_version) {
  BackupStatus status = backup_detail::read_status(directory);
  status.last_success_at = now_text();
  status.last_success_file = result.path.filename().string();
  status.last_success_bytes = result.bytes;
  status.schema_version = schema_version;
  backup_detail::write_status(directory, status);
}

void update_failure_status(const std::filesystem::path& directory, std::string_view reason) {
  BackupStatus status = backup_detail::read_status(directory);
  status.last_failure_at = now_text();
  status.last_failure_reason = std::string(reason);
  status.schema_version = target_schema_version();
  backup_detail::write_status(directory, status);
}

void count_databases(const std::filesystem::path& directory, BackupStatus& status) {
  std::error_code error;
  if (!std::filesystem::is_directory(directory, error)) {
    return;
  }
  for (const auto& item : std::filesystem::directory_iterator(directory, error)) {
    if (error) {
      break;
    }
    if (item.is_regular_file(error) && item.path().extension() == ".db") {
      ++status.backup_count;
    }
  }
}

bool has_today_daily_file(const std::filesystem::path& directory, const std::string& today) {
  std::error_code error;
  if (!std::filesystem::is_directory(directory, error)) {
    return false;
  }
  for (const auto& item : std::filesystem::directory_iterator(directory, error)) {
    if (error) {
      break;
    }
    if (!item.is_regular_file(error)) {
      continue;
    }
    std::string stamp;
    std::string month;
    if (backup_detail::parse_daily_name(item.path(), stamp, month) && stamp.rfind(today, 0) == 0) {
      return true;
    }
  }
  return false;
}

} // namespace

BackupStatus backup_status(const std::filesystem::path& directory) {
  BackupStatus status = backup_detail::read_status(directory);
  count_databases(directory, status);
  return status;
}

bool daily_backup_due(const std::filesystem::path& directory) {
  const std::string today = today_stamp();
  const BackupStatus status = backup_detail::read_status(directory);
  if (status.last_success_at.size() >= 10 && status.last_success_at.substr(0, 10) == today_text()) {
    return false;
  }
  return !has_today_daily_file(directory, today);
}

DailyBackupOutcome run_daily_backup(Db& db, const std::filesystem::path& data_dir,
                                    const std::filesystem::path& backup_dir) {
  DailyBackupOutcome outcome;
  const std::filesystem::path directory = service_directory(data_dir, backup_dir);
  ensure_backup_directory(directory);
  backup_detail::BackupDirLock lock(directory);
  if (!lock.held()) {
    outcome.skipped = "另一进程正在备份";
    return outcome;
  }
  if (!daily_backup_due(directory)) {
    outcome.skipped = "今天已备份";
    return outcome;
  }

  try {
    outcome.backup = backup_database(db, directory, "daily");
    outcome.ran = true;
    try {
      outcome.retention = apply_daily_retention(directory);
    } catch (const std::exception& error) {
      log_warn(std::string("每日备份保留策略执行失败：") + error.what());
    }

    update_success_status(directory, outcome.backup, db.schema_version());
    backup_detail::audit_backup(db, true, "daily", std::to_string(outcome.backup.bytes) + " 字节");
    log_info("每日备份完成：" + path_to_utf8(outcome.backup.path));
  } catch (const std::exception& error) {
    record_backup_failure(db, data_dir, "daily", error.what(), directory);
    throw;
  }
  return outcome;
}

void record_backup_failure(Db& db, const std::filesystem::path& data_dir, std::string_view tag,
                           std::string_view reason, const std::filesystem::path& backup_dir) {
  update_failure_status(service_directory(data_dir, backup_dir), reason);
  backup_detail::audit_backup(db, false, tag, reason);
  log_error("备份失败（" + std::string(tag) + "）：" + std::string(reason));
}

BackupResult run_manual_backup(Db& db, const std::filesystem::path& data_dir,
                               const std::filesystem::path& backup_dir) {
  const std::filesystem::path directory = service_directory(data_dir, backup_dir);
  ensure_backup_directory(directory);
  backup_detail::BackupDirLock lock(directory);
  if (!lock.held()) {
    throw AppError("BACKUP_BUSY", "另一个备份任务正在进行，请稍后重试。");
  }
  try {
    const BackupResult result = backup_database(db, directory, "manual");
    update_success_status(directory, result, db.schema_version());
    backup_detail::audit_backup(db, true, "manual", std::to_string(result.bytes) + " 字节");
    log_info("手动备份完成：" + path_to_utf8(result.path));
    return result;
  } catch (const std::exception& error) {
    record_backup_failure(db, data_dir, "manual", error.what(), directory);
    throw;
  }
}

bool database_writable(Db& db) {
  bool writable = false;
  try {
    db.write_raw([&](Conn& connection) {
      try {
        exec_sql(connection, "BEGIN IMMEDIATE;");
      } catch (...) {
        return;
      }
      try {
        exec_sql(connection, "ROLLBACK;");
        writable = true;
      } catch (...) {
        writable = false;
      }
    });
  } catch (...) {
    writable = false;
  }
  return writable;
}

} // namespace xiaotu
