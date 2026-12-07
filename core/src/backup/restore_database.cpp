#include "backup_internal.h"

#include <system_error>

#include "xiaotu/audit.h"
#include "xiaotu/error.h"
#include "xiaotu/log.h"
#include "xiaotu/platform.h"

namespace xiaotu {
namespace {

// 回滚前先清掉半截库与 -wal/-shm，再拷回安全备份；空串表示成功。
std::string rollback_to_safety(const std::filesystem::path& target,
                               const std::filesystem::path& safety) {
  std::error_code error;
  for (const char* suffix : {"", "-wal", "-shm"}) {
    const std::filesystem::path sidecar = target.string() + suffix;
    if (std::filesystem::exists(sidecar, error)) {
      std::filesystem::remove(sidecar, error);
      if (error) {
        return "无法清理目标文件：" + error.message();
      }
    }
  }
  std::filesystem::copy_file(safety, target, std::filesystem::copy_options::overwrite_existing,
                             error);
  if (error) {
    return "无法写回安全备份：" + error.message();
  }
  return {};
}

std::string restore_audit_detail(std::string_view origin, std::string_view source_name,
                                 int schema_version, const std::filesystem::path& safety_backup,
                                 bool target_existed, std::string_view failure) {
  std::string detail = "来源: " + std::string(origin.empty() ? "未知" : origin) +
                       "；备份: " + std::string(source_name);
  if (!failure.empty()) {
    detail += "；失败原因: " + std::string(failure);
  } else {
    detail += "；schema: v" + std::to_string(schema_version);
  }
  detail += "；恢复前安全备份: ";
  if (!safety_backup.empty()) {
    detail += safety_backup.filename().string();
  } else {
    detail += target_existed ? "无（在创建安全备份前失败）" : "无（目标库原本不存在）";
  }
  return detail;
}

// 恢复出来的库可能没有 audit_log（v5 之前）或已损坏，此时退化为日志。
void audit_restore(const std::filesystem::path& database_path, std::string_view actor,
                   std::string_view origin, std::string_view source_name, int schema_version,
                   const std::filesystem::path& safety_backup, bool target_existed,
                   std::string_view failure) {
  if (actor.empty() || !std::filesystem::exists(database_path))
    return;
  const std::string detail = restore_audit_detail(origin, source_name, schema_version,
                                                  safety_backup, target_existed, failure);
  try {
    Db db(database_path, 1);
    if (db.schema_version() < 5) {
      log_warn("恢复审计跳过：目标库 schema 早于 v5，没有 audit_log");
      return;
    }
    db.write([&](Conn& conn) {
      audit_write_as(conn, actor, "restore", "database", 0, source_name, detail);
    });
  } catch (const std::exception& error) {
    log_warn("恢复审计写入失败: " + std::string(error.what()));
  }
}

std::filesystem::path create_safety_backup(const std::filesystem::path& database_path,
                                           const std::filesystem::path& directory,
                                           std::error_code& error) {
  if (!std::filesystem::exists(database_path)) {
    return {};
  }
  // 先 checkpoint，让单文件安全备份包含 WAL 中已提交的内容。
  sqlite3* connection = nullptr;
  if (sqlite3_open(path_to_utf8(database_path).c_str(), &connection) == SQLITE_OK) {
    sqlite3_exec(connection, "PRAGMA wal_checkpoint(TRUNCATE);", nullptr, nullptr, nullptr);
    sqlite3_close(connection);
  }
  const std::filesystem::path safety =
      backup_detail::unique_path(directory, "pre-restore-" + backup_detail::timestamp_tag());
  std::filesystem::copy_file(database_path, safety,
                             std::filesystem::copy_options::overwrite_existing, error);
  if (error) {
    throw AppError("RESTORE_FAILED", "无法创建恢复前备份：" + error.message());
  }
  return safety;
}

void replace_database(const std::filesystem::path& source,
                      const std::filesystem::path& database_path, RestoreResult& result,
                      std::error_code& error) {
  try {
    for (const char* suffix : {"", "-wal", "-shm"}) {
      const std::filesystem::path sidecar = database_path.string() + suffix;
      if (std::filesystem::exists(sidecar)) {
        std::filesystem::remove(sidecar, error);
        if (error) {
          throw AppError("RESTORE_FAILED", "无法清理旧数据库文件：" + error.message());
        }
      }
    }
    std::filesystem::copy_file(source, database_path,
                               std::filesystem::copy_options::overwrite_existing, error);
    if (error) {
      throw AppError("RESTORE_FAILED", "复制备份失败：" + error.message());
    }
    verify_database(database_path);
    result.bytes = std::filesystem::file_size(database_path);
  } catch (const std::exception& failure) {
    // 已删除/覆盖目标库时必须回滚，不能留下半截库。
    std::string message = std::string("恢复失败：") + failure.what();
    if (!result.safety_backup.empty()) {
      const std::string rollback_error = rollback_to_safety(database_path, result.safety_backup);
      if (rollback_error.empty()) {
        message +=
            "；已回滚到恢复前状态（安全备份 " + result.safety_backup.filename().string() + "）";
      } else {
        message += "；回滚失败：" + rollback_error + "，请手工用安全备份恢复：" +
                   result.safety_backup.string();
        log_error(message);
      }
    }
    throw AppError("RESTORE_FAILED", message);
  }
}

} // namespace

RestoreResult restore_database(const std::filesystem::path& source,
                               const std::filesystem::path& database_path, std::string_view actor,
                               std::string_view origin, const std::filesystem::path& backup_dir) {
  RestoreResult result;
  result.path = database_path;
  const std::string source_name = source.filename().string();
  const bool target_existed = std::filesystem::exists(database_path);
  try {
    verify_database(source);
    ensure_restore_compatible(source);
    result.schema_version = backup_schema_version(source);
    std::error_code error;
    const auto absolute_source = std::filesystem::absolute(source, error);
    const auto absolute_target = std::filesystem::absolute(database_path, error);
    if (absolute_source == absolute_target) {
      throw AppError("INVALID_INPUT", "恢复源与目标数据库相同");
    }

    const std::filesystem::path directory =
        backup_dir.empty() ? database_path.parent_path() / "backups" : backup_dir;
    ensure_backup_directory(directory);
    result.safety_backup = create_safety_backup(database_path, directory, error);
    replace_database(source, database_path, result, error);
  } catch (const std::exception& error) {
    audit_restore(database_path, actor, origin, source_name, 0, result.safety_backup,
                  target_existed, error.what());
    throw;
  }
  audit_restore(database_path, actor, origin, source_name, result.schema_version,
                result.safety_backup, target_existed, {});
  return result;
}

} // namespace xiaotu
