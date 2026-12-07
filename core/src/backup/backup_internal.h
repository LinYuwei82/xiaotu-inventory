#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#include <sqlite3.h>

#include "xiaotu/backup.h"

namespace xiaotu::backup_detail {

std::string timestamp_tag();

std::filesystem::path unique_path(const std::filesystem::path& directory, std::string_view name);

// app-YYYYMMDD-HHMMSS-daily[-N].db；成功时拆出时间戳与 YYYYMM。
bool parse_daily_name(const std::filesystem::path& path, std::string& stamp, std::string& month);

void write_status(const std::filesystem::path& directory, const BackupStatus& status);
BackupStatus read_status(const std::filesystem::path& directory);

// 备份成功/失败都写 audit_log；数据库不可写时退化为日志。
void audit_backup(Db& db, bool success, std::string_view tag, std::string_view detail);

// 备份目录级互斥；异常退出留下的锁超过两小时视为失效。
class BackupDirLock {
public:
  explicit BackupDirLock(const std::filesystem::path& directory);
  ~BackupDirLock();

  BackupDirLock(const BackupDirLock&) = delete;
  BackupDirLock& operator=(const BackupDirLock&) = delete;

  bool held() const {
    return held_;
  }

private:
  bool stale() const;

  std::filesystem::path path_;
  bool held_ = false;
};

// SQLite 语句的小型 RAII 包装；prepare 失败时 ok() 为 false。
class RawStmt {
public:
  RawStmt(sqlite3* db, const char* sql);
  ~RawStmt();

  RawStmt(const RawStmt&) = delete;
  RawStmt& operator=(const RawStmt&) = delete;

  bool ok() const {
    return stmt_ != nullptr;
  }
  void bind_text(int index, std::string_view value);
  bool step();
  std::int64_t i64(int column) const;
  std::string text(int column) const;

private:
  sqlite3_stmt* stmt_ = nullptr;
};

} // namespace xiaotu::backup_detail
