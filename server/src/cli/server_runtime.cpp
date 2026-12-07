#include "server_runtime.h"

#include <cstdlib>
#include <iostream>
#include <string>

#include "xiaotu/backup.h"
#include "xiaotu/context.h"
#include "xiaotu/customer_service.h"
#include "xiaotu/edition.h"
#include "xiaotu/error.h"
#include "xiaotu/instance_lock.h"
#include "xiaotu/migrations.h"
#include "xiaotu/permissions.h"
#include "xiaotu/platform_paths.h"
#include "xiaotu/runtime_tuning.h"
#include "xiaotu/services.h"

namespace xiaotu::cli {
namespace {

void resolve_data_and_config(const Options& options, RuntimeConfig& runtime) {
  runtime.data_dir = options.data_dir.empty() ? xiaotu::platform::app_data_dir() : options.data_dir;
  const char* env_config = std::getenv("XIAOTU_CONFIG");
  bool config_explicit = false;
  if (!options.config_path.empty()) {
    runtime.config_path = options.config_path;
    config_explicit = true;
  } else if (env_config != nullptr && *env_config != '\0') {
    runtime.config_path = env_config;
    config_explicit = true;
  } else {
    runtime.config_path = runtime.data_dir / "config.toml";
  }

  std::error_code config_error;
  if (std::filesystem::exists(runtime.config_path, config_error)) {
    runtime.file_config = xiaotu::load_config_file(runtime.config_path);
    runtime.config_loaded = true;
  } else if (config_explicit) {
    throw xiaotu::AppError("NOT_FOUND",
                           "指定的配置文件不存在：" + runtime.config_path.string());
  }
  // 配置文件里的数据目录只在不带 --data 时生效；它不会反过来改变配置文件的查找位置。
  if (options.data_dir.empty() && runtime.file_config.data_dir.has_value()) {
    runtime.data_dir = *runtime.file_config.data_dir;
  }
}

void resolve_listen_and_log(const Options& options, RuntimeConfig& runtime) {
  runtime.backup_dir = xiaotu::resolve_backup_dir(
      runtime.data_dir, runtime.file_config.backup_dir.value_or(""));
  runtime.listen = !options.listen.empty()
                       ? options.listen
                       : runtime.file_config.listen.value_or("0.0.0.0");
  runtime.port = options.port.has_value() ? *options.port
                                          : runtime.file_config.port.value_or(8080);

  if (const char* env = std::getenv("XIAOTU_LOG_DIR"); env != nullptr && *env != '\0') {
    runtime.log_dir = env;
  } else if (runtime.file_config.log_dir.has_value()) {
    runtime.log_dir = *runtime.file_config.log_dir;
  } else {
    runtime.log_dir = runtime.data_dir / "logs";
  }
  std::string level_text;
  if (const char* env = std::getenv("XIAOTU_LOG_LEVEL"); env != nullptr && *env != '\0') {
    level_text = env;
  } else {
    level_text = runtime.file_config.log_level.value_or("info");
  }
  runtime.log_options.directory = runtime.log_dir;
  runtime.log_options.level = xiaotu::parse_log_level(level_text);
}

void log_config_loaded(const Options& options, const RuntimeConfig& runtime,
                       const BootTiming& timing) {
  xiaotu::log_info(std::string("启动 版本=") + XIAOTU_VERSION +
                   " 模式=" + (options.server ? "server" : "local") +
                   " 数据目录=" + runtime.data_dir.string() + " 监听=" +
                   (options.server ? runtime.listen + ":" + std::to_string(runtime.port)
                                   : "127.0.0.1:自动"));
  xiaotu::log_info("启动耗时 阶段=配置与日志 elapsed=" + std::to_string(timing.elapsed_ms()) +
                   "ms");
  for (const auto& warning : runtime.file_config.warnings) {
    xiaotu::log_warn(warning);
  }
}

void prepare_database(const RuntimeConfig& runtime, BootTiming& timing,
                      std::unique_ptr<xiaotu::Db>& db) {
  const xiaotu::RuntimeTuning tuning = xiaotu::load_runtime_tuning();
  xiaotu::log_runtime_tuning(tuning);
  db = std::make_unique<xiaotu::Db>(
      runtime.database_path, tuning.db_read_connections,
      std::chrono::milliseconds(tuning.db_write_wait_ms));
  db->set_slow_sql_threshold_ms(static_cast<std::uint64_t>(tuning.slow_sql_ms));
  xiaotu::log_info("启动耗时 阶段=数据库打开 elapsed=" + std::to_string(timing.elapsed_ms()) +
                   "ms");
  xiaotu::log_info("写事务持久性 " + db->durability_text() +
                   "（审核/反审核/收付款临时切换 FULL）");
}

}  // namespace

long long BootTiming::elapsed_ms() const {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now() - started)
      .count();
}

RuntimeConfig load_runtime_config(const Options& options, BootTiming& timing) {
  RuntimeConfig runtime;
  resolve_data_and_config(options, runtime);
  resolve_listen_and_log(options, runtime);
  std::filesystem::create_directories(runtime.data_dir);
  runtime.database_path = runtime.data_dir / "app.db";
  xiaotu::init_logging(runtime.log_options);
  log_config_loaded(options, runtime, timing);
  return runtime;
}

void detect_data_dir_warning(RuntimeConfig& runtime) {
  if (const std::string sync = xiaotu::platform::sync_service_for(runtime.data_dir);
      !sync.empty()) {
    runtime.data_dir_warning =
        "数据目录位于 " + sync +
        " 同步目录内，多台设备同时打开可能损坏数据库；"
        "请退出程序后把数据目录迁回本地磁盘（默认 "
        "~/Library/Application Support/com.simem.xiaotu/）。";
    xiaotu::log_warn(runtime.data_dir_warning);
  }
}

bool network_edition_allowed(const Options& options) {
  if (!options.server ||
      xiaotu::EditionPolicy::instance().available("deployment.network")) {
    return true;
  }
  const std::string message =
      "FEATURE_UNAVAILABLE: 当前版本（" +
      std::string(xiaotu::EditionPolicy::instance().label()) +
      "）不提供网络版部署（deployment.network）";
  std::cout << message << std::endl;
  xiaotu::log_error(message);
  xiaotu::shutdown_logging();
  return false;
}

InstanceLockStatus acquire_instance_lock(const Options& options, const RuntimeConfig& runtime,
                                         xiaotu::InstanceLock& lock) {
  if (maintenance_only(options) || lock.acquire(runtime.data_dir)) {
    return InstanceLockStatus::acquired;
  }
  std::cout << "已有小兔进销存实例在使用该数据目录"
            << (lock.holder_pid().empty() ? "" : "（PID " + lock.holder_pid() + "）")
            << "，本次启动已退出。如果确认没有其他实例，可删除锁文件后重试："
            << lock.lock_path().string() << std::endl;
  xiaotu::log_warn("单实例锁被占用: " + lock.lock_path().string());
  if (!options.restore_from.empty()) {
    std::cout << "恢复需要独占数据目录，请先停止服务再重试。" << std::endl;
    xiaotu::log_error("恢复被拒绝：数据目录被其他实例占用");
    return InstanceLockStatus::restore_denied;
  }
  return InstanceLockStatus::another_instance;
}

void print_startup_banner(const Options& options, const RuntimeConfig& runtime) {
  std::cout << "小兔进销存 " << XIAOTU_VERSION << " (" << xiaotu::platform::name()
            << (options.server ? " / 网络版" : " / 单机版") << ")\n"
            << "配置:     " << runtime.config_path.string()
            << (runtime.config_loaded ? "（已加载）" : "（未找到，使用内置默认）") << "\n"
            << "数据目录: " << runtime.data_dir.string() << "\n"
            << "数据库:   " << runtime.database_path.string() << "\n"
            << "日志:     " << runtime.log_dir.string() << " 级别 "
            << xiaotu::log_level_name(runtime.log_options.level) << "\n"
            << "监听:     "
            << (options.server
                    ? runtime.listen + ":" + std::to_string(runtime.port)
                    : std::string("127.0.0.1:自动端口"))
            << std::endl;
  if (!runtime.data_dir_warning.empty()) {
    std::cout << "警告: " << runtime.data_dir_warning << std::endl;
  }
}

DatabaseSession::DatabaseSession(const RuntimeConfig& runtime, BootTiming& timing) {
  prepare_database(runtime, timing, db_);
}

DatabaseSession::~DatabaseSession() {
  // 与旧 cli_main 的局部析构顺序一致：Services 先销毁，随后 join 后台修补线程。
  services_.reset();
  if (repair_thread_.joinable()) repair_thread_.join();
}

void DatabaseSession::repair_credit_mirror() {
  std::size_t repaired = 0;
  db_->write([&](xiaotu::Conn& conn) {
    repaired = xiaotu::repair_customer_credit_mirror(conn);
  });
  if (repaired > 0) {
    xiaotu::log_info("信用额度镜像修补 " + std::to_string(repaired) + " 条");
    std::cout << "信用额度镜像修补: " << repaired << " 条" << std::endl;
  }
}

void DatabaseSession::start_credit_mirror_repair(bool synchronous) {
  if (synchronous) {
    repair_credit_mirror();
    return;
  }
  repair_thread_ = std::thread([this] {
    xiaotu::set_system_context();
    repair_credit_mirror();
  });
}

void DatabaseSession::migrate_and_prepare_services(const RuntimeConfig& runtime,
                                                   bool database_existed, BootTiming& timing) {
  const int previous_version = static_cast<int>(db_->schema_version());
  if (database_existed && previous_version > 0 &&
      previous_version < xiaotu::target_schema_version()) {
    const auto snapshot = xiaotu::backup_database(
        *db_, runtime.backup_dir, "pre-v" + std::to_string(previous_version));
    std::cout << "迁移前备份: " << snapshot.path.string() << std::endl;
    xiaotu::log_info("迁移前备份 " + snapshot.path.string() +
                     " 字节=" + std::to_string(snapshot.bytes));
  }
  xiaotu::migrate(*db_);
  xiaotu::log_info("启动耗时 阶段=迁移 elapsed=" + std::to_string(timing.elapsed_ms()) + "ms");
  // 历史分裂修补：partner 额度为 0 而 customer 镜像非 0 时并回 partner（幂等）。
  // 未升版的常规启动放到后台写事务；migrate 实际升版时保持同步。
  start_credit_mirror_repair(db_->schema_version() != previous_version || !database_existed);
  xiaotu::load_role_permissions(*db_);
  xiaotu::log_info("启动耗时 阶段=角色加载 elapsed=" + std::to_string(timing.elapsed_ms()) + "ms");
  std::cout << "数据库结构版本: v" << db_->schema_version() << std::endl;
  xiaotu::log_info("数据库结构版本 v" + std::to_string(db_->schema_version()));

  services_ = std::make_unique<xiaotu::Services>(*db_);
  services_->backup_dir = runtime.backup_dir;
  services_->docs.set_credit_limit_mode(runtime.file_config.credit_limit_mode.value_or("warn"));
}

std::vector<std::string> capture_launch_args(int argc, char** argv) {
  std::vector<std::string> launch_args;
  launch_args.reserve(static_cast<std::size_t>(argc));
  for (int index = 0; index < argc; ++index) {
    launch_args.emplace_back(argv[index] == nullptr ? "" : argv[index]);
  }
  return launch_args;
}

}  // namespace xiaotu::cli
