#include <chrono>
#include <filesystem>
#include <iostream>
#include <string>
#include <utility>

#include "cli/daily_backup_scheduler.h"
#include "cli/maintenance_commands.h"
#include "cli/server_lifecycle.h"
#include "cli/server_runtime.h"

#include "xiaotu/context.h"
#include "xiaotu/http_server.h"
#include "xiaotu/ids.h"
#include "xiaotu/instance_lock.h"
#include "xiaotu/log.h"
#include "xiaotu/services.h"
#include "win_encoding/encoding.h"

#if defined(__APPLE__) && defined(XIAOTU_WEBVIEW_SHELL)
#include "webview.h"
#define XIAOTU_HAS_WEBVIEW 1
#endif

namespace {

// Windows 控制台默认使用系统代码页（简体中文为 936），而日志与提示按 UTF-8 输出，
// 不切代码页会在 cmd 里显示成「灏忓厰…」这类乱码。实现收敛在 modules/win_encoding：
// 仅在 stdout 真的是控制台时切换，重定向到文件或管道时字节保持 UTF-8 不变。
void configure_console_encoding() { win_encoding::init_console(); }

int finish_startup_failure(const std::exception& error) {
  xiaotu::log_error(std::string("启动失败: ") + error.what());
  std::cerr << "启动失败: " << error.what() << std::endl;
  xiaotu::shutdown_logging();
  return 1;
}

int run_service(const xiaotu::cli::Options& options, xiaotu::cli::RuntimeConfig& runtime,
                xiaotu::cli::DatabaseSession& database, xiaotu::cli::BootTiming& boot,
                int argc, char** argv) {
  xiaotu::cli::DailyBackupScheduler backup_scheduler(database.db(), runtime.data_dir,
                                                     runtime.backup_dir);
  backup_scheduler.start();

  const std::string token = xiaotu::random_hex(32);
  xiaotu::ServerInfo info = xiaotu::cli::make_server_info(options, runtime, argc, argv);
  xiaotu::HttpServer http(database.services(), std::move(info), token);
  xiaotu::cli::install_signal_handlers();

  int bound_port = 0;
  if (!options.server) {
    if (!xiaotu::cli::bind_and_start_service(http, database.db(), "127.0.0.1", 0, runtime,
                                             boot, bound_port)) {
      return 1;
    }
    std::string url;
    xiaotu::cli::print_local_addresses(bound_port, token, url);
#if defined(XIAOTU_HAS_WEBVIEW)
    const int code = xiaotu::platform::run_webview(url, "小兔进销存");
    return xiaotu::cli::stop_service(http, code);
#else
    std::cout << "当前构建未包含 WebView 壳，请用浏览器打开上面的访问地址。" << std::endl;
    xiaotu::cli::wait_for_stop(http);
    return xiaotu::cli::stop_service(http);
#endif
  }

  if (!xiaotu::cli::bind_and_start_service(http, database.db(), runtime.listen, runtime.port,
                                           runtime, boot, bound_port)) {
    return 1;
  }
  xiaotu::cli::print_network_addresses(database.services(), runtime, argv[0], bound_port);
  xiaotu::cli::wait_for_stop(http);
  return xiaotu::cli::stop_service(http);
}

int run(int argc, char** argv, xiaotu::cli::BootTiming& boot) {
  const xiaotu::cli::Options options = xiaotu::cli::parse_args(argc, argv);
  if (options.show_help) {
    xiaotu::cli::print_usage(argv[0]);
    return 0;
  }

  xiaotu::cli::RuntimeConfig runtime = xiaotu::cli::load_runtime_config(options, boot);
  if (!xiaotu::cli::network_edition_allowed(options)) return 2;
  xiaotu::cli::detect_data_dir_warning(runtime);

  xiaotu::InstanceLock instance_lock;
  const auto lock_status =
      xiaotu::cli::acquire_instance_lock(options, runtime, instance_lock);
  if (lock_status != xiaotu::cli::InstanceLockStatus::acquired) {
    xiaotu::shutdown_logging();
    return lock_status == xiaotu::cli::InstanceLockStatus::restore_denied ? 1 : 0;
  }

  xiaotu::cli::print_startup_banner(options, runtime);
#if defined(XIAOTU_HAS_WEBVIEW)
  // 窗口先行：备份/每日备份/只读预览/恢复不开窗；正常启动与设口令仍显示 splash。
  if (!options.server && !xiaotu::cli::maintenance_only(options) &&
      options.restore_from.empty()) {
    xiaotu::platform::show_splash("小兔进销存");
  }
#endif

  xiaotu::cli::validate_restore_options(options);
  if (!options.restore_from.empty()) {
    return xiaotu::cli::restore_database_command(options, runtime);
  }
  xiaotu::cli::apply_pending_restore_command(runtime);
  if (!xiaotu::cli::recover_update_before_service(options, runtime)) return 1;

  const bool database_existed = std::filesystem::exists(runtime.database_path);
  xiaotu::cli::validate_maintenance_database(options, runtime, database_existed);
  xiaotu::cli::DatabaseSession database(runtime, boot);
  if (const auto result = xiaotu::cli::run_pre_migration_maintenance(
          options, runtime, database.db(), database_existed)) {
    return *result;
  }

  database.migrate_and_prepare_services(runtime, database_existed, boot);
  if (const auto result =
          xiaotu::cli::run_set_password_command(options, database.services())) {
    return *result;
  }

  return run_service(options, runtime, database, boot, argc, argv);
}

}  // namespace

int main(int argc, char** argv) {
  const auto boot_t0 = std::chrono::steady_clock::now();
  configure_console_encoding();
  // CLI 是独立于 HTTP 会话的执行者，入口处显式声明系统身份。
  xiaotu::set_system_context();
  xiaotu::cli::BootTiming boot{boot_t0};
  try {
    return run(argc, argv, boot);
  } catch (const std::exception& error) {
    return finish_startup_failure(error);
  }
}
