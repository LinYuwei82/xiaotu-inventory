#include "backup_internal.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <system_error>

#include "xiaotu/migrations.h"
#include "xiaotu/platform.h"

namespace xiaotu {
namespace {

// file_clock 与 system_clock 纪元不同，用当前值求偏移后换算，避免 C++20 clock_cast。
std::string file_modified_text(const std::filesystem::path& path) {
  std::error_code error;
  const auto file_time = std::filesystem::last_write_time(path, error);
  if (error) {
    return {};
  }
  const auto offset = std::filesystem::file_time_type::clock::now().time_since_epoch() -
                      std::chrono::system_clock::now().time_since_epoch();
  const auto system_time = std::chrono::system_clock::time_point(
      std::chrono::duration_cast<std::chrono::system_clock::duration>(file_time.time_since_epoch() -
                                                                      offset));
  const std::time_t seconds = std::chrono::system_clock::to_time_t(system_time);
  const std::tm local = local_time(seconds);
  char buffer[32] = {};
  std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", &local);
  return buffer;
}

bool has_table(sqlite3* connection, const char* name) {
  backup_detail::RawStmt stmt(
      connection, "SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name = ?;");
  if (!stmt.ok()) {
    return false;
  }
  stmt.bind_text(1, name);
  return stmt.step() && stmt.i64(0) > 0;
}

BackupFileInfo read_backup_info(const std::filesystem::directory_entry& entry,
                                std::error_code& error) {
  BackupFileInfo info;
  info.path = entry.path();
  info.file = entry.path().filename().string();
  info.bytes = entry.file_size(error);
  if (error) {
    info.bytes = 0;
    error.clear();
  }
  info.modified_at = file_modified_text(entry.path());
  try {
    info.schema_version = backup_schema_version(entry.path());
    info.readable = info.schema_version > 0;
    if (!info.readable) {
      info.error = "无法识别数据库结构版本";
    }
  } catch (const std::exception& failure) {
    info.readable = false;
    info.error = failure.what();
  }
  return info;
}

bool open_for_inspection(const std::filesystem::path& backup, BackupInspection& result,
                         sqlite3*& connection) {
  const std::string path_text = path_to_utf8(backup);
  if (sqlite3_open_v2(path_text.c_str(), &connection, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK) {
    return true;
  }
  if (connection != nullptr) {
    sqlite3_close(connection);
  }
  result.error_code = "BACKUP_INVALID";
  result.error_message = "无法打开备份文件（可能已损坏或不是 SQLite 数据库）";
  return false;
}

bool check_app_tables(sqlite3* connection) {
  try {
    return has_table(connection, "schema_migration") && has_table(connection, "doc_header");
  } catch (const std::exception&) {
    return false;
  }
}

bool finish_schema_inspection(const std::filesystem::path& backup, BackupInspection& result) {
  try {
    result.schema_version = backup_schema_version(backup);
  } catch (const std::exception& failure) {
    result.error_code = "SCHEMA_UNKNOWN";
    result.error_message = failure.what();
    return false;
  }
  if (result.schema_version <= 0) {
    result.error_code = "SCHEMA_UNKNOWN";
    result.error_message = "无法识别备份的数据库结构版本";
    return false;
  }
  if (result.schema_version > result.current_schema_version) {
    result.error_code = "SCHEMA_TOO_NEW";
    result.error_message = "备份为 v" + std::to_string(result.schema_version) +
                           "，高于当前程序支持的 v" +
                           std::to_string(result.current_schema_version) + "，请先升级程序再恢复";
    return false;
  }
  result.compatible = true;
  result.will_migrate = result.schema_version < result.current_schema_version;
  result.ok = true;
  return true;
}

} // namespace

std::vector<BackupFileInfo> list_backups(const std::filesystem::path& directory) {
  std::vector<BackupFileInfo> items;
  std::error_code error;
  if (!std::filesystem::is_directory(directory, error)) {
    return items;
  }
  for (const auto& entry : std::filesystem::directory_iterator(directory, error)) {
    if (error) {
      break;
    }
    if (!entry.is_regular_file(error) || error) {
      error.clear();
      continue;
    }
    if (entry.path().extension() != ".db") {
      continue;
    }
    items.push_back(read_backup_info(entry, error));
  }
  std::sort(items.begin(), items.end(),
            [](const BackupFileInfo& left, const BackupFileInfo& right) {
              if (left.modified_at != right.modified_at) {
                return left.modified_at > right.modified_at;
              }
              return left.file > right.file;
            });
  return items;
}

BackupInspection inspect_backup(const std::filesystem::path& backup) {
  BackupInspection result;
  result.current_schema_version = target_schema_version();
  std::error_code error;
  if (!std::filesystem::exists(backup, error) || !std::filesystem::is_regular_file(backup, error)) {
    result.error_code = "BACKUP_NOT_FOUND";
    result.error_message = "备份文件不存在：" + backup.filename().string();
    return result;
  }
  result.bytes = std::filesystem::file_size(backup, error);
  if (error) {
    result.bytes = 0;
    error.clear();
  }
  result.modified_at = file_modified_text(backup);

  sqlite3* connection = nullptr;
  if (!open_for_inspection(backup, result, connection)) {
    return result;
  }
  try {
    backup_detail::RawStmt integrity(connection, "PRAGMA integrity_check;");
    result.integrity_ok = integrity.ok() && integrity.step() && integrity.text(0) == "ok";
  } catch (const std::exception&) {
    result.integrity_ok = false;
  }
  if (!result.integrity_ok) {
    sqlite3_close(connection);
    result.error_code = "BACKUP_INVALID";
    result.error_message = "备份文件完整性检查未通过";
    return result;
  }
  result.is_app_database = check_app_tables(connection);
  sqlite3_close(connection);
  if (!result.is_app_database) {
    result.error_code = "NOT_APP_DATABASE";
    result.error_message = "不是本程序的数据库（缺少 schema_migration 或 doc_header 表）";
    return result;
  }
  finish_schema_inspection(backup, result);
  return result;
}

} // namespace xiaotu
