#pragma once

#include <optional>

#include "cli_options.h"
#include "server_runtime.h"

namespace xiaotu {
class Db;
class Services;
}

namespace xiaotu::cli {

// --restore 与备份命令互斥；在任何文件替换前校验。
void validate_restore_options(const Options& options);

// --restore：成功时完成日志关闭并返回 0。
int restore_database_command(const Options& options, const RuntimeConfig& runtime);

void apply_pending_restore_command(const RuntimeConfig& runtime);

// 正常服务启动前处理更新回滚；失败时打印并关闭日志，调用方返回 1。
bool recover_update_before_service(const Options& options, const RuntimeConfig& runtime);

// 数据库存在性检查必须早于 Db 打开，保持旧错误路径。
void validate_maintenance_database(const Options& options, const RuntimeConfig& runtime,
                                   bool database_existed);

// 依次处理 backup、partner-preview、backup-daily。返回值非空表示进程应立即退出。
std::optional<int> run_pre_migration_maintenance(const Options& options,
                                                 const RuntimeConfig& runtime, xiaotu::Db& db,
                                                 bool database_existed);

// --set-password 在迁移和 Services 装配后执行；未指定用户时返回 nullopt。
std::optional<int> run_set_password_command(const Options& options, xiaotu::Services& services);

}  // namespace xiaotu::cli
