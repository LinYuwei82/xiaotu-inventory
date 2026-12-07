#include "backup_internal.h"

#include <algorithm>

#include "xiaotu/error.h"
#include "xiaotu/log.h"
#include "xiaotu/migrations.h"
#include "xiaotu/platform.h"

namespace xiaotu {

int backup_schema_version(const std::filesystem::path& backup) {
  sqlite3* connection = nullptr;
  const std::string path = path_to_utf8(backup);
  if (sqlite3_open_v2(path.c_str(), &connection, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
    if (connection != nullptr) {
      sqlite3_close(connection);
    }
    throw AppError("BACKUP_INVALID", "无法打开备份文件：" + path);
  }

  int version = 0;
  try {
    backup_detail::RawStmt migrations(connection,
                                      "SELECT COALESCE(MAX(version), 0) FROM schema_migration;");
    if (migrations.ok() && migrations.step()) {
      version = static_cast<int>(migrations.i64(0));
    }
  } catch (...) {
    // 旧库可能还没有 schema_migration 表，退回 user_version。
  }
  try {
    backup_detail::RawStmt pragma(connection, "PRAGMA user_version;");
    if (pragma.ok() && pragma.step()) {
      version = std::max(version, static_cast<int>(pragma.i64(0)));
    }
  } catch (...) {
    // 读不到 user_version 时保留上面的结果。
  }
  sqlite3_close(connection);
  return version;
}

void ensure_restore_compatible(const std::filesystem::path& backup) {
  const int source = backup_schema_version(backup);
  const int target = target_schema_version();
  if (source <= 0) {
    throw AppError("SCHEMA_UNKNOWN",
                   "无法识别备份的数据库结构版本（缺少 schema_migration / user_version），"
                   "为避免覆盖现有数据，已拒绝恢复：" +
                       path_to_utf8(backup));
  }
  if (source > target) {
    throw AppError("SCHEMA_TOO_NEW", "备份的数据库结构版本为 v" + std::to_string(source) +
                                         "，高于当前程序支持的 v" + std::to_string(target) +
                                         "，请先把程序升级到对应版本再恢复。");
  }
  if (source < target) {
    log_warn("恢复的备份结构版本 v" + std::to_string(source) + " 低于当前 v" +
             std::to_string(target) + "，恢复后将在启动时自动迁移");
  }
}

void verify_backup_schema(const std::filesystem::path& backup, int expected_version) {
  const int actual = backup_schema_version(backup);
  const int supported = target_schema_version();
  if (actual <= 0) {
    throw AppError("BACKUP_SCHEMA_UNKNOWN",
                   "备份未记录有效的数据库结构版本，不可用于恢复：" + backup.filename().string());
  }
  if (actual != expected_version) {
    throw AppError("BACKUP_SCHEMA_MISMATCH",
                   "备份记录的数据库结构版本为 v" + std::to_string(actual) + "，与源库 v" +
                       std::to_string(expected_version) + " 不一致，已判定该备份不可用。");
  }
  if (actual > supported) {
    throw AppError("BACKUP_SCHEMA_TOO_NEW",
                   "备份的数据库结构版本为 v" + std::to_string(actual) + "，高于当前程序支持的 v" +
                       std::to_string(supported) + "，已判定该备份不可用。");
  }
}

} // namespace xiaotu
