#include "maintenance_commands.h"

#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>

#include "xiaotu/backup.h"
#include "xiaotu/db.h"
#include "xiaotu/error.h"
#include "xiaotu/log.h"
#include "xiaotu/partner_preview.h"
#include "xiaotu/relayup_bridge.h"
#include "xiaotu/restore_wizard.h"
#include "xiaotu/services.h"
#include "xiaotu/update.h"
#include "xiaotu/update_intent.h"
#include "xiaotu/user_service.h"

namespace xiaotu::cli {
namespace {

int finish_maintenance() {
  xiaotu::shutdown_logging();
  return 0;
}

int run_manual_backup(const RuntimeConfig& runtime, xiaotu::Db& db) {
  const auto snapshot = xiaotu::run_manual_backup(db, runtime.data_dir, runtime.backup_dir);
  std::cout << "备份完成: " << snapshot.path.string() << " (" << snapshot.bytes << " 字节)"
            << std::endl;
  xiaotu::log_info("手动备份 " + snapshot.path.string() +
                   " 字节=" + std::to_string(snapshot.bytes));
  return finish_maintenance();
}

int run_partner_preview(const Options& options, xiaotu::Db& db) {
  if (db.schema_version() < 19) {
    throw xiaotu::AppError("MIGRATION_REQUIRED",
                           "数据库版本低于 v19，缺少税号字段；请先正常启动一次完成迁移");
  }
  const xiaotu::PartnerPreviewReport report = xiaotu::partner_merge_preview(db);
  if (options.partner_preview_format == "json") {
    std::cout << xiaotu::partner_preview_json(report);
  } else if (options.partner_preview_format == "csv") {
    std::cout << xiaotu::partner_preview_csv(report);
  } else {
    std::cout << xiaotu::partner_preview_text(report);
  }
  return finish_maintenance();
}

int run_daily_backup(const RuntimeConfig& runtime, xiaotu::Db& db) {
  const xiaotu::DailyBackupOutcome outcome =
      xiaotu::run_daily_backup(db, runtime.data_dir, runtime.backup_dir);
  if (outcome.ran) {
    std::cout << "每日备份完成: " << outcome.backup.path.string() << " ("
              << outcome.backup.bytes << " 字节)，清理旧备份 "
              << outcome.retention.removed << " 份" << std::endl;
  } else {
    std::cout << "跳过每日备份: " << outcome.skipped << std::endl;
  }
  return finish_maintenance();
}

void print_pending_restore(const xiaotu::RestoreOutcome& outcome) {
  if (outcome.ok) {
    std::cout << "已按网页向导恢复: " << outcome.file << " schema=v" << outcome.schema_version;
    if (!outcome.safety_backup.empty()) {
      std::cout << "，恢复前备份: " << outcome.safety_backup;
    }
    std::cout << std::endl;
  } else {
    std::cout << "网页向导恢复失败: " << outcome.error_message << std::endl;
  }
}

}  // namespace

void validate_restore_options(const Options& options) {
  if (!options.restore_from.empty() && (options.backup || options.backup_daily)) {
    throw xiaotu::AppError("BAD_ARGUMENT",
                           "--backup / --backup-daily 与 --restore 不能同时使用");
  }
}

int restore_database_command(const Options& options, const RuntimeConfig& runtime) {
  // 命令行没有登录用户：审计 actor 固定为 cli，不伪造用户身份。
  const auto restore = xiaotu::restore_database(options.restore_from, runtime.database_path, "cli",
                                                "命令行", runtime.backup_dir);
  std::cout << "恢复完成: " << restore.path.string() << " (" << restore.bytes
            << " 字节) schema=v" << restore.schema_version;
  if (!restore.safety_backup.empty()) {
    std::cout << "，恢复前备份: " << restore.safety_backup.filename().string();
  }
  std::cout << std::endl;
  xiaotu::log_info("恢复数据库 " + restore.path.string() +
                   " 字节=" + std::to_string(restore.bytes) +
                   " schema=v" + std::to_string(restore.schema_version));
  return finish_maintenance();
}

void apply_pending_restore_command(const RuntimeConfig& runtime) {
  // 必须在打开数据库之前完成文件替换，否则会与连接、WAL 冲突。
  if (const auto outcome = xiaotu::apply_pending_restore(
          runtime.data_dir, runtime.database_path, runtime.backup_dir)) {
    print_pending_restore(*outcome);
  }
}

bool recover_update_before_service(const Options& options, const RuntimeConfig& runtime) {
  if (!service_start(options)) return true;
  const xiaotu::UpdateRollbackOutcome rollback = xiaotu::recover_pending_update(
      runtime.data_dir, runtime.database_path, runtime.backup_dir,
      static_cast<int>(xiaotu::current_build_number()), xiaotu::relayup_handoff_active());
  if (!rollback.ok) {
    std::cerr << "更新回滚失败，已拒绝启动以保留现场: " << rollback.message << std::endl;
    xiaotu::log_error(rollback.message);
    xiaotu::shutdown_logging();
    return false;
  }
  if (rollback.restored) {
    std::cout << "已按更新前备份回滚数据库: " << rollback.message << std::endl;
  }
  return true;
}

void validate_maintenance_database(const Options& options, const RuntimeConfig& runtime,
                                   bool database_existed) {
  if (options.backup && !database_existed) {
    throw xiaotu::AppError("NOT_FOUND",
                           "数据库不存在，无法备份：" + runtime.database_path.string());
  }
  if (options.partner_preview && !database_existed) {
    throw xiaotu::AppError("NOT_FOUND",
                           "数据库不存在，无法预览：" + runtime.database_path.string());
  }
}

std::optional<int> run_pre_migration_maintenance(const Options& options,
                                                 const RuntimeConfig& runtime,
                                                 xiaotu::Db& db,
                                                 bool database_existed) {
  if (options.backup) return run_manual_backup(runtime, db);
  // 只读预览必须在迁移之前执行，避免老库被顺带升级。
  if (options.partner_preview) return run_partner_preview(options, db);
  if (options.backup_daily) {
    // 旧实现在 Db 打开后才检查；保留这一顺序，避免改变失败时的文件副作用。
    if (!database_existed) {
      throw xiaotu::AppError("NOT_FOUND",
                             "数据库不存在，无法备份：" + runtime.database_path.string());
    }
    return run_daily_backup(runtime, db);
  }
  return std::nullopt;
}

std::optional<int> run_set_password_command(const Options& options,
                                            xiaotu::Services& services) {
  if (options.set_password_user.empty()) return std::nullopt;
  const char* password = std::getenv("XIAOTU_PASSWORD");
  if (password == nullptr || *password == '\0') {
    throw xiaotu::AppError("BAD_ARGUMENT", "请通过环境变量 XIAOTU_PASSWORD 提供新口令");
  }
  const xiaotu::UserRow user = services.users.find_by_username(options.set_password_user);
  services.users.set_password(user.id, password);
  std::cout << "口令已更新: " << user.username << std::endl;
  xiaotu::log_info("更新用户口令 " + user.username);
  return finish_maintenance();
}

}  // namespace xiaotu::cli
