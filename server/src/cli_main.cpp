#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "xiaotu/audit.h"
#include "xiaotu/backup.h"
#include "xiaotu/config.h"
#include "xiaotu/context.h"
#include "xiaotu/customer_service.h"
#include "xiaotu/db.h"
#include "xiaotu/edition.h"
#include "xiaotu/error.h"
#include "xiaotu/http_server.h"
#include "xiaotu/ids.h"
#include "xiaotu/instance_lock.h"
#include "xiaotu/log.h"
#include "xiaotu/migrations.h"
#include "xiaotu/partner_preview.h"
#include "xiaotu/permissions.h"
#include "xiaotu/platform_paths.h"
#include "xiaotu/relayup_bridge.h"
#include "xiaotu/restore_wizard.h"
#include "xiaotu/runtime_tuning.h"
#include "xiaotu/services.h"
#include "xiaotu/update.h"
#include "xiaotu/update_intent.h"
#include "win_encoding/encoding.h"

#include "nlohmann/json.hpp"

#if defined(__APPLE__) && defined(XIAOTU_WEBVIEW_SHELL)
#include "webview.h"
#define XIAOTU_HAS_WEBVIEW 1
#endif

#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace {

// Windows 控制台默认使用系统代码页（简体中文为 936），而日志与提示按 UTF-8 输出，
// 不切代码页会在 cmd 里显示成「灏忓厰…」这类乱码。实现收敛在 modules/win_encoding：
// 仅在 stdout 真的是控制台时切换，重定向到文件或管道时字节保持 UTF-8 不变。
void configure_console_encoding() {
  win_encoding::init_console();
}

std::atomic<bool> g_stop{false};

void on_signal(int) { g_stop = true; }

struct Options {
  bool server = false;
  std::optional<int> port;
  std::string listen;
  std::filesystem::path data_dir;
  std::filesystem::path config_path;
  bool backup = false;
  bool backup_daily = false;
  std::filesystem::path restore_from;
  std::string set_password_user;
  bool partner_preview = false;
  std::string partner_preview_format = "text";
  bool show_help = false;
};

void print_usage(const char* program) {
  std::cout << "小兔进销存 " << XIAOTU_VERSION << "\n\n"
            << "用法: " << program << " [选项]\n\n"
            << "不带参数启动 = 单机模式（仅监听 127.0.0.1；有 WebView 壳时打开窗口，否则打印浏览器地址）\n"
            << "  --server        以网络版启动，默认监听 0.0.0.0\n"
            << "  --port <端口>   网络版监听端口，默认 8080\n"
            << "  --listen <地址> 网络版监听地址，默认 0.0.0.0\n"
            << "  --data <目录>   数据目录，默认为系统应用数据目录\n"
            << "  --config <文件> 配置文件；默认依次查找 $XIAOTU_CONFIG、<数据目录>/config.toml\n"
            << "  --backup        立即生成一次数据库备份并退出\n"
            << "  --backup-daily  今天尚未成功备份时生成每日备份并清理旧备份（供定时任务调用）\n"
            << "  --restore <文件> 用指定备份覆盖当前数据库并退出（先自动留安全备份）\n"
            << "  --set-password <用户名> 用环境变量 XIAOTU_PASSWORD 设置该用户口令并退出\n"
            << "  --partner-preview 只读预览客户/供应商重复候选并退出\n"
            << "  --partner-preview-format <text|json|csv> 预览输出格式，默认 text\n"
            << "  --version       输出版本号\n"
            << "  --help          输出本帮助\n"
            << "\n配置优先级：命令行 > 环境变量 > config.toml > 内置默认。\n";
}

Options parse_args(int argc, char** argv) {
  Options options;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--server") {
      options.server = true;
    } else if (arg == "--port" && i + 1 < argc) {
      const std::string value = argv[++i];
      // std::stoi 会接受 "8080abc" 这种前缀数字，也可能抛 invalid_argument/out_of_range，
      // 这里统一转成可读的参数错误。
      try {
        std::size_t used = 0;
        options.port = std::stoi(value, &used);
        if (used != value.size()) throw std::invalid_argument("trailing");
      } catch (const std::exception&) {
        throw xiaotu::AppError("BAD_ARGUMENT", "--port 需要 1–65535 的整数，收到: " + value);
      }
    } else if (arg == "--listen" && i + 1 < argc) {
      options.listen = argv[++i];
    } else if (arg == "--config" && i + 1 < argc) {
      options.config_path = argv[++i];
    } else if (arg == "--data" && i + 1 < argc) {
      options.data_dir = argv[++i];
    } else if (arg == "--backup") {
      options.backup = true;
    } else if (arg == "--backup-daily") {
      options.backup_daily = true;
    } else if (arg == "--restore" && i + 1 < argc) {
      options.restore_from = argv[++i];
    } else if (arg == "--set-password" && i + 1 < argc) {
      options.set_password_user = argv[++i];
    } else if (arg == "--partner-preview") {
      options.partner_preview = true;
    } else if (arg == "--partner-preview-format" && i + 1 < argc) {
      options.partner_preview_format = argv[++i];
    } else if (arg == "--version") {
      std::cout << XIAOTU_VERSION << std::endl;
      std::exit(0);
    } else if (arg == "--help" || arg == "-h") {
      options.show_help = true;
    } else {
      throw xiaotu::AppError("BAD_ARGUMENT", "无法识别的参数: " + arg);
    }
  }
  if (options.port.has_value() && (*options.port < 1 || *options.port > 65535)) {
    throw xiaotu::AppError("BAD_ARGUMENT", "--port 应在 1–65535 之间");
  }
  if (options.partner_preview_format != "text" && options.partner_preview_format != "json" &&
      options.partner_preview_format != "csv") {
    throw xiaotu::AppError("BAD_ARGUMENT", "--partner-preview-format 只支持 text/json/csv");
  }
  return options;
}

std::string local_url(const std::string& base, const std::string& token) {
  return base + "/#t=" + token;
}

// 进程内每日备份：启动时检查一次，之后每 30 分钟检查一次。
// 单机版不常驻也没关系，下次启动会补上当天缺失的备份；与外部 cron 并发时由目录锁互斥。
class DailyBackupScheduler {
 public:
  DailyBackupScheduler(xiaotu::Db& db, std::filesystem::path data_dir,
                       std::filesystem::path backup_dir)
      : db_(db), data_dir_(std::move(data_dir)), backup_dir_(std::move(backup_dir)) {}

  ~DailyBackupScheduler() { stop(); }

  void start() {
    thread_ = std::thread([this] { loop(); });
  }

  void stop() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      running_.store(false);
    }
    cv_.notify_all();
    if (thread_.joinable()) {
      thread_.join();
    }
  }

 private:
  void loop() {
    xiaotu::set_system_context();
    while (running_.load()) {
      // 首检延时（方案：启动速度优化 P1-5）：先等 60s 再跑首次备份，
      // 避开启动期与首请求抢 DB/磁盘；「补当天备份」语义不变（下次启动仍会补）。
      {
        std::unique_lock<std::mutex> lock(mutex_);
        if (cv_.wait_for(lock, std::chrono::minutes(1), [this] { return !running_.load(); })) {
          return;
        }
      }
      try {
        const xiaotu::DailyBackupOutcome outcome =
            xiaotu::run_daily_backup(db_, data_dir_, backup_dir_);
        if (outcome.ran) {
          xiaotu::log_info("每日备份完成，清理旧备份 " +
                           std::to_string(outcome.retention.removed) + " 份");
        }
      } catch (const std::exception& error) {
        xiaotu::log_error(std::string("每日备份失败：") + error.what());
      }
      std::unique_lock<std::mutex> lock(mutex_);
      cv_.wait_for(lock, std::chrono::minutes(30), [this] { return !running_.load(); });
    }
  }

  xiaotu::Db& db_;
  std::filesystem::path data_dir_;
  std::filesystem::path backup_dir_;
  std::thread thread_;
  std::mutex mutex_;
  std::condition_variable cv_;
  std::atomic<bool> running_{true};
};

}  // namespace

int main(int argc, char** argv) {
  // 启动耗时打点（方案：启动速度优化 P0-1）：main 入口起表，各阶段落日志，
  // 用于量化优化前后差异；日志不可用的早期阶段静默跳过。
  const auto boot_t0 = std::chrono::steady_clock::now();
  auto stage_ms = [boot_t0]() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now() - boot_t0)
        .count();
  };
  configure_console_encoding();
  // CLI 是独立于 HTTP 会话的执行者，入口处显式声明系统身份，
  // 由它触发的数据写入与审计不再依赖上下文默认值。
  xiaotu::set_system_context();
  try {
    const Options options = parse_args(argc, argv);
    if (options.show_help) {
      print_usage(argv[0]);
      return 0;
    }

    // ---- 配置解析：命令行 > 环境变量 > config.toml > 内置默认 ----
    std::filesystem::path data_dir =
        options.data_dir.empty() ? xiaotu::platform::app_data_dir() : options.data_dir;

    std::filesystem::path config_path;
    const char* env_config = std::getenv("XIAOTU_CONFIG");
    bool config_explicit = false;
    if (!options.config_path.empty()) {
      config_path = options.config_path;
      config_explicit = true;
    } else if (env_config != nullptr && *env_config != '\0') {
      config_path = env_config;
      config_explicit = true;
    } else {
      config_path = data_dir / "config.toml";
    }

    xiaotu::ConfigValues file_config;
    bool config_loaded = false;
    std::error_code config_error;
    if (std::filesystem::exists(config_path, config_error)) {
      file_config = xiaotu::load_config_file(config_path);
      config_loaded = true;
    } else if (config_explicit) {
      throw xiaotu::AppError("NOT_FOUND", "指定的配置文件不存在：" + config_path.string());
    }
    // 配置文件里的数据目录只在不带 --data 时生效；它不会反过来改变配置文件的查找位置。
    if (options.data_dir.empty() && file_config.data_dir.has_value()) {
      data_dir = *file_config.data_dir;
    }
    // 备份目录：[storage] backup_dir 空/未配置 → <data_dir>/backups；
    // 相对路径按数据目录解析，不受启动 cwd 影响。
    const std::filesystem::path backup_dir =
        xiaotu::resolve_backup_dir(data_dir, file_config.backup_dir.value_or(""));

    const std::string listen =
        !options.listen.empty() ? options.listen : file_config.listen.value_or("0.0.0.0");
    const int port = options.port.has_value() ? *options.port : file_config.port.value_or(8080);

    std::filesystem::path log_dir;
    if (const char* env = std::getenv("XIAOTU_LOG_DIR"); env != nullptr && *env != '\0') {
      log_dir = env;
    } else if (file_config.log_dir.has_value()) {
      log_dir = *file_config.log_dir;
    } else {
      log_dir = data_dir / "logs";
    }
    std::string level_text;
    if (const char* env = std::getenv("XIAOTU_LOG_LEVEL"); env != nullptr && *env != '\0') {
      level_text = env;
    } else {
      level_text = file_config.log_level.value_or("info");
    }

    std::filesystem::create_directories(data_dir);
    const std::filesystem::path database_path = data_dir / "app.db";

    xiaotu::LogOptions log_options;
    log_options.directory = log_dir;
    log_options.level = xiaotu::parse_log_level(level_text);
    xiaotu::init_logging(log_options);
    xiaotu::log_info(std::string("启动 版本=") + XIAOTU_VERSION +
                     " 模式=" + (options.server ? "server" : "local") +
                     " 数据目录=" + data_dir.string() + " 监听=" +
                     (options.server ? listen + ":" + std::to_string(port) : "127.0.0.1:自动"));
    xiaotu::log_info("启动耗时 阶段=配置与日志 elapsed=" + std::to_string(stage_ms()) + "ms");

    // 网络版部署是版本能力：当前版本隐藏时直接拒绝启动，而不是悄悄退回单机。
    if (options.server &&
        !xiaotu::EditionPolicy::instance().available("deployment.network")) {
      const std::string message =
          "FEATURE_UNAVAILABLE: 当前版本（" + std::string(xiaotu::EditionPolicy::instance().label()) +
          "）不提供网络版部署（deployment.network）";
      std::cout << message << std::endl;
      xiaotu::log_error(message);
      xiaotu::shutdown_logging();
      return 2;
    }

    // 同步目录检测：只告警不拦截，指引用户把数据目录迁回本地磁盘。
    std::string data_dir_warning;
    if (const std::string sync = xiaotu::platform::sync_service_for(data_dir); !sync.empty()) {
      data_dir_warning = "数据目录位于 " + sync +
                         " 同步目录内，多台设备同时打开可能损坏数据库；"
                         "请退出程序后把数据目录迁到本地磁盘（默认 "
                         "~/Library/Application Support/com.simem.xiaotu/）。";
      xiaotu::log_warn(data_dir_warning);
    }

    // 单实例锁：同一数据目录只允许一个实例写库。--backup/--backup-daily 允许
    // 运行中执行（只读快照），不参与锁；--set-password 会迁移并写库，必须抢锁，
    // 避免旧实例运行期间并发改 schema 或写口令。--restore 必须在停服时执行，
    // 照常抢锁，抢不到就提示已有实例在运行。
    const bool maintenance_only = options.backup || options.backup_daily ||
                                  options.partner_preview;
    // --restore 必须在停服时执行，抢不到锁属于失败；--backup/--backup-daily 可与
    // 运行中的实例并存（VACUUM INTO 是只读快照），--partner-preview 是只读预览，
    // 它们不参与锁，也不存在「抢锁失败」。
    const bool exclusive_action = !options.restore_from.empty();
    xiaotu::InstanceLock instance_lock;
    if (!maintenance_only && !instance_lock.acquire(data_dir)) {
      std::cout << "已有小兔进销存实例在使用该数据目录"
                << (instance_lock.holder_pid().empty()
                        ? ""
                        : "（PID " + instance_lock.holder_pid() + "）")
                << "，本次启动已退出。如果确认没有其他实例，可删除锁文件后重试："
                << instance_lock.lock_path().string() << std::endl;
      xiaotu::log_warn("单实例锁被占用: " + instance_lock.lock_path().string());
      if (exclusive_action) {
        std::cout << "恢复需要独占数据目录，请先停止服务再重试。" << std::endl;
        xiaotu::log_error("恢复被拒绝：数据目录被其他实例占用");
        xiaotu::shutdown_logging();
        return 1;
      }
      xiaotu::shutdown_logging();
      return 0;
    }

    std::cout << "小兔进销存 " << XIAOTU_VERSION << " (" << xiaotu::platform::name()
              << (options.server ? " / 网络版" : " / 单机版") << ")\n"
              << "配置:     " << config_path.string()
              << (config_loaded ? "（已加载）" : "（未找到，使用内置默认）") << "\n"
              << "数据目录: " << data_dir.string() << "\n"
              << "数据库:   " << database_path.string() << "\n"
              << "日志:     " << log_dir.string() << " 级别 "
              << xiaotu::log_level_name(log_options.level) << "\n"
              << "监听:     "
              << (options.server ? listen + ":" + std::to_string(port) : std::string("127.0.0.1:自动端口"))
              << std::endl;
    if (!data_dir_warning.empty()) {
      std::cout << "警告: " << data_dir_warning << std::endl;
    }

#if defined(XIAOTU_HAS_WEBVIEW)
    // 窗口先行（方案：启动速度优化 P1-3）：单机版正常启动先建窗显示 splash，
    // 数据库打开/迁移等重活跑完后 run_webview 复用同一窗口加载业务页；
    // 维护命令（--backup/--restore/--set-password/--partner-preview）不开窗口。
    if (!options.server && !maintenance_only && options.restore_from.empty()) {
      xiaotu::platform::show_splash("小兔进销存");
    }
#endif

    if (!options.restore_from.empty()) {
      if (options.backup || options.backup_daily) {
        throw xiaotu::AppError("BAD_ARGUMENT", "--backup / --backup-daily 与 --restore 不能同时使用");
      }
      // 命令行没有登录用户：审计 actor 固定为 cli，不伪造用户身份。
      const auto restore =
          xiaotu::restore_database(options.restore_from, database_path, "cli", "命令行",
                                   backup_dir);
      std::cout << "恢复完成: " << restore.path.string() << " (" << restore.bytes
                << " 字节) schema=v" << restore.schema_version;
      if (!restore.safety_backup.empty()) {
        std::cout << "，恢复前备份: " << restore.safety_backup.filename().string();
      }
      std::cout << std::endl;
      xiaotu::log_info("恢复数据库 " + restore.path.string() +
                       " 字节=" + std::to_string(restore.bytes) +
                       " schema=v" + std::to_string(restore.schema_version));
      xiaotu::shutdown_logging();
      return 0;
    }

    // 网页向导发起的恢复：必须在打开数据库之前完成文件替换，否则会与运行中的
    // 连接、WAL 冲突。失败时 restore_database 已回滚到恢复前状态，结果写盘供界面展示。
    if (const auto outcome = xiaotu::apply_pending_restore(data_dir, database_path, backup_dir)) {
      if (outcome->ok) {
        std::cout << "已按网页向导恢复: " << outcome->file << " schema=v"
                  << outcome->schema_version;
        if (!outcome->safety_backup.empty()) {
          std::cout << "，恢复前备份: " << outcome->safety_backup;
        }
        std::cout << std::endl;
      } else {
        std::cout << "网页向导恢复失败: " << outcome->error_message << std::endl;
      }
    }

    // 正常启动前先处理「未完成的更新意图」：relayup 已把旧二进制恢复回来后，
    // 这里用更新前备份恢复数据库，并把被丢弃的新库另存为 rollback-<时间戳>.db。
    // 维护命令（备份/恢复/改口令/预览）不参与，避免误回滚。
    const bool service_start = !maintenance_only && options.restore_from.empty() &&
                               options.set_password_user.empty();
    if (service_start) {
      const xiaotu::UpdateRollbackOutcome rollback = xiaotu::recover_pending_update(
          data_dir, database_path, backup_dir,
          static_cast<int>(xiaotu::current_build_number()),
          xiaotu::relayup_handoff_active());
      if (!rollback.ok) {
        std::cerr << "更新回滚失败，已拒绝启动以保留现场: " << rollback.message << std::endl;
        xiaotu::log_error(rollback.message);
        xiaotu::shutdown_logging();
        return 1;
      }
      if (rollback.restored) {
        std::cout << "已按更新前备份回滚数据库: " << rollback.message << std::endl;
      }
    }

    const bool database_existed = std::filesystem::exists(database_path);
    if (options.backup && !database_existed) {
      throw xiaotu::AppError("NOT_FOUND", "数据库不存在，无法备份：" + database_path.string());
    }
    if (options.partner_preview && !database_existed) {
      throw xiaotu::AppError("NOT_FOUND", "数据库不存在，无法预览：" + database_path.string());
    }
    // 容量参数在打开数据库前定型：读连接池与写锁等待都只在这里生效，
    // 导出并发/HTTP 工作线程在 HttpServer 构造时从同一组环境变量读取。
    const xiaotu::RuntimeTuning tuning = xiaotu::load_runtime_tuning();
    xiaotu::log_runtime_tuning(tuning);
    xiaotu::Db db(database_path, tuning.db_read_connections,
                  std::chrono::milliseconds(tuning.db_write_wait_ms));
    db.set_slow_sql_threshold_ms(static_cast<std::uint64_t>(tuning.slow_sql_ms));
    xiaotu::log_info("启动耗时 阶段=数据库打开 elapsed=" + std::to_string(stage_ms()) + "ms");
    xiaotu::log_info("写事务持久性 " + db.durability_text() +
                     "（审核/反审核/收付款临时切换 FULL）");
    if (options.backup) {
      const auto snapshot = xiaotu::run_manual_backup(db, data_dir, backup_dir);
      std::cout << "备份完成: " << snapshot.path.string() << " (" << snapshot.bytes
                << " 字节)" << std::endl;
      xiaotu::log_info("手动备份 " + snapshot.path.string() +
                       " 字节=" + std::to_string(snapshot.bytes));
      xiaotu::shutdown_logging();
      return 0;
    }

    // 只读预览：必须在迁移之前执行，避免老库被顺带升级。
    // 只读 customer/supplier/ar_ap_entry，不写业务表、不做合并。
    if (options.partner_preview) {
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
      xiaotu::shutdown_logging();
      return 0;
    }

    if (options.backup_daily) {
      if (!database_existed) {
        throw xiaotu::AppError("NOT_FOUND", "数据库不存在，无法备份：" + database_path.string());
      }
      const xiaotu::DailyBackupOutcome outcome =
          xiaotu::run_daily_backup(db, data_dir, backup_dir);
      if (outcome.ran) {
        std::cout << "每日备份完成: " << outcome.backup.path.string() << " ("
                  << outcome.backup.bytes << " 字节)，清理旧备份 "
                  << outcome.retention.removed << " 份" << std::endl;
      } else {
        std::cout << "跳过每日备份: " << outcome.skipped << std::endl;
      }
      xiaotu::shutdown_logging();
      return 0;
    }

    const int previous_version = db.schema_version();
    if (database_existed && previous_version > 0 &&
        previous_version < xiaotu::target_schema_version()) {
      const auto snapshot = xiaotu::backup_database(
          db, backup_dir, "pre-v" + std::to_string(previous_version));
      std::cout << "迁移前备份: " << snapshot.path.string() << std::endl;
      xiaotu::log_info("迁移前备份 " + snapshot.path.string() +
                       " 字节=" + std::to_string(snapshot.bytes));
    }
    xiaotu::migrate(db);
    xiaotu::log_info("启动耗时 阶段=迁移 elapsed=" + std::to_string(stage_ms()) + "ms");
    // 历史分裂修补：partner 额度为 0 而 customer 镜像非 0 时并回 partner（幂等）。
    // v28 已搬过数据，这里只兜底被旧版本/外部工具写歪的库。
    // 后移（方案：启动速度优化 P1-4）：未升版的常规启动挪到后台写事务，
    // 不占启动关键路径、不与首请求抢写锁；migrate 实际升版时保持同步，迁移完立刻修平。
    auto run_credit_mirror_repair = [&db] {
      std::size_t repaired = 0;
      db.write([&](xiaotu::Conn& conn) { repaired = xiaotu::repair_customer_credit_mirror(conn); });
      if (repaired > 0) {
        xiaotu::log_info("信用额度镜像修补 " + std::to_string(repaired) + " 条");
        std::cout << "信用额度镜像修补: " << repaired << " 条" << std::endl;
      }
    };
    std::thread repair_thread;
    struct RepairJoin {
      std::thread& t;
      ~RepairJoin() {
        if (t.joinable()) t.join();
      }
    } repair_join{repair_thread};
    if (db.schema_version() != previous_version || !database_existed) {
      run_credit_mirror_repair();
    } else {
      repair_thread = std::thread([run_credit_mirror_repair] {
        xiaotu::set_system_context();
        run_credit_mirror_repair();
      });
    }
    xiaotu::load_role_permissions(db);
    xiaotu::log_info("启动耗时 阶段=角色加载 elapsed=" + std::to_string(stage_ms()) + "ms");
    std::cout << "数据库结构版本: v" << db.schema_version() << std::endl;
    xiaotu::log_info("数据库结构版本 v" + std::to_string(db.schema_version()));

    xiaotu::Services services(db);
    services.backup_dir = backup_dir;
    services.docs.set_credit_limit_mode(file_config.credit_limit_mode.value_or("warn"));
    if (!options.set_password_user.empty()) {
      const char* password = std::getenv("XIAOTU_PASSWORD");
      if (password == nullptr || *password == '\0') {
        throw xiaotu::AppError("BAD_ARGUMENT",
                               "请通过环境变量 XIAOTU_PASSWORD 提供新口令");
      }
      const xiaotu::UserRow user =
          services.users.find_by_username(options.set_password_user);
      services.users.set_password(user.id, password);
      std::cout << "口令已更新: " << user.username << std::endl;
      xiaotu::log_info("更新用户口令 " + user.username);
      xiaotu::shutdown_logging();
      return 0;
    }

    // 每日备份调度：单机版与网络版都在进程内兜底；网络版还可用 deploy 下的 timer/cron。
    DailyBackupScheduler backup_scheduler(db, data_dir, backup_dir);
    backup_scheduler.start();

    // 更新引擎：1.0.34 起默认 relayup。现场需要退回旧路径时，在
    // <数据目录>/config.toml 写 [update] engine = "legacy" 并重启即可；
    // XIAOTU_UPDATE_ENGINE 只用于联调/临时覆盖，优先级高于配置文件。
    std::string update_engine = file_config.update_engine.value_or("relayup");
    if (const char* engine_env = std::getenv("XIAOTU_UPDATE_ENGINE");
        engine_env != nullptr && *engine_env != '\0') {
      update_engine = engine_env;
    }
    if (update_engine != "legacy" && update_engine != "relayup") {
      throw xiaotu::AppError("BAD_CONFIG",
                             "update.engine / XIAOTU_UPDATE_ENGINE 只能是 legacy 或 relayup");
    }

    const std::string token = xiaotu::random_hex(32);
    std::vector<std::string> launch_args;
    launch_args.reserve(static_cast<std::size_t>(argc));
    for (int index = 0; index < argc; ++index) {
      launch_args.emplace_back(argv[index] == nullptr ? "" : argv[index]);
    }
    xiaotu::ServerInfo info{
        .mode = options.server ? "server" : "local",
        .app_name = "小兔进销存",
        .version = XIAOTU_VERSION,
        .data_dir_warning = data_dir_warning,
        .data_dir = data_dir.string(),
        .database_path = database_path.string(),
        .listen_host = options.server ? listen : std::string{},
        .backup_dir = backup_dir.string(),
        .backup_dir_custom =
            file_config.backup_dir.has_value() && !file_config.backup_dir->empty(),
        .update_engine = update_engine,
        .update_manifest_file = file_config.update_manifest_file.value_or(""),
        .update_manifest_url = file_config.update_manifest_url.value_or(""),
        .update_channel = file_config.update_channel.value_or("stable"),
        .update_min_supported_version =
            file_config.update_min_supported_version.value_or(""),
        .update_rollout_percent = file_config.update_rollout_percent.value_or(100),
        .update_public_key_file = file_config.update_public_key_file.value_or(""),
        .update_verifier_python =
            file_config.update_verifier_python.value_or("python3"),
        .update_verifier_script = file_config.update_verifier_script.value_or(""),
        .update_auto_check = file_config.update_auto_check.value_or(true),
        .update_prefetch = file_config.update_prefetch.value_or(true),
        .launch_args = std::move(launch_args),
    };
    xiaotu::HttpServer http(services, info, token);

    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);

    // relayup 交接后的新进程：数据库已打开并迁移、端口已绑定但尚未接单。
    // 先跑真实业务探针，通过后才向 relayup 报告 ready 并开始 serve；
    // 任一步失败都报告 failure 并以非 0 退出，由 relayup 回滚二进制。
    auto apply_update_handoff = [&](xiaotu::Db& database) -> bool {
      if (!xiaotu::relayup_handoff_active()) {
        return true;
      }
      const int build = static_cast<int>(xiaotu::current_build_number());
      xiaotu::append_update_timeline(
          data_dir, "new_process_start",
          "version=" + std::string(xiaotu::current_product_version()) +
              " build=" + std::to_string(build));
      const xiaotu::UpdateProbeResult probe =
          xiaotu::run_business_probe(database, data_dir, xiaotu::target_schema_version());
      if (!probe.ok) {
        xiaotu::append_update_timeline(data_dir, "probe_failed", probe.error);
        xiaotu::log_error("更新业务探针失败：" + probe.error);
        xiaotu::relayup_report_failure(build, probe.error);
        return false;
      }
      xiaotu::append_update_timeline(data_dir, "probe_passed", "schema=v" +
                                                                   std::to_string(
                                                                       database.schema_version()));
      std::string ready_error;
      if (!xiaotu::relayup_report_ready(build, ready_error)) {
        xiaotu::append_update_timeline(data_dir, "ready_failed", ready_error);
        xiaotu::log_error("relayup ready 报告失败：" + ready_error);
        return false;
      }
      xiaotu::append_update_timeline(data_dir, "ready_ack", "build=" + std::to_string(build));
      xiaotu::UpdateIntentRecord intent;
      if (xiaotu::read_update_intent(data_dir, intent)) {
        std::string state_error;
        if (!xiaotu::update_intent_state(data_dir, "committed", "", &state_error)) {
          xiaotu::log_warn("更新意图状态写入失败：" + state_error);
        }
        xiaotu::remove_update_intent(data_dir);
      }
      xiaotu::append_update_timeline(data_dir, "committed", "build=" + std::to_string(build));
      xiaotu::log_info("更新已提交，开始对外服务 build=" + std::to_string(build));
      return true;
    };

    if (!options.server) {
      const int port = http.bind("127.0.0.1", 0);
      xiaotu::log_info("监听 127.0.0.1:" + std::to_string(port));
      if (!apply_update_handoff(db)) {
        xiaotu::log_error("更新探针未通过，进程退出以触发 relayup 回滚");
        xiaotu::shutdown_logging();
        return 1;
      }
      http.serve_async();
      xiaotu::log_info("启动耗时 阶段=就绪可访问 elapsed=" + std::to_string(stage_ms()) + "ms");
      const std::string base = "http://127.0.0.1:" + std::to_string(port);
      std::string url = local_url(base, token);
#if defined(XIAOTU_DEV_WEB)
      const char* dev = std::getenv("XIAOTU_DEV_URL");
      const std::string dev_url = dev != nullptr && *dev != '\0' ? dev : "http://127.0.0.1:5173";
      url = dev_url + "/?api=" + base + "#t=" + token;
      std::cout << "开发态前端: " << dev_url << "（修改 web/ 后刷新即可，无需重新编译）" << std::endl;
#endif
      // 一次性访问地址含 bootstrap token：走 stderr 而不是 stdout，
      // 避免服务化/launchd 场景把令牌写进日志；Windows 壳的 stdout/stderr
      // 汇入同一管道，解析 /#t= 不受影响。
      std::cout << "服务地址: " << base << std::endl;
      std::cerr << "访问地址: " << url << std::endl;
      // 机器可读握手行（单行 ASCII JSON，解析实现见 shell/common/endpoint.h）：
      // 桌面壳据 pid 确认这是自己拉起的实例，直接取 url，不再解析中文或依赖输出编码。
      // token 仍然只出现在 stderr，不写 stdout、不落盘、不进日志。
      {
        unsigned long long pid = 0;
#if defined(_WIN32)
        pid = static_cast<unsigned long long>(GetCurrentProcessId());
#else
        pid = static_cast<unsigned long long>(getpid());
#endif
        const nlohmann::json endpoint{
            {"schema", 1},
            {"version", xiaotu::current_product_version()},
            {"build", static_cast<unsigned long long>(xiaotu::current_build_number())},
            {"pid", pid},
            {"port", port},
            {"base_url", base},
            {"url", url},
        };
        std::cerr << "XIAOTU_ENDPOINT " << endpoint.dump() << std::endl;
      }
#if defined(XIAOTU_HAS_WEBVIEW)
      const int code = xiaotu::platform::run_webview(url, "小兔进销存");
      http.stop();
      xiaotu::log_info("退出");
      xiaotu::shutdown_logging();
      return code;
#else
      std::cout << "当前构建未包含 WebView 壳，请用浏览器打开上面的访问地址。" << std::endl;
      while (!g_stop && http.serving()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
      }
      http.stop();
      xiaotu::log_info("退出");
      xiaotu::shutdown_logging();
      return 0;
#endif
    }

    const int bound_port = http.bind(listen, port);
    xiaotu::log_info("监听 " + listen + ":" + std::to_string(bound_port));
    if (!apply_update_handoff(db)) {
      xiaotu::log_error("更新探针未通过，进程退出以触发 relayup 回滚");
      xiaotu::shutdown_logging();
      return 1;
    }
    http.serve_async();
    xiaotu::log_info("启动耗时 阶段=就绪可访问 elapsed=" + std::to_string(stage_ms()) + "ms");
    std::cout << "服务地址: http://" << listen << ":" << bound_port << "/\n"
              << "局域网访问时，把监听地址换成本机 IP；使用用户名与口令登录。" << std::endl;
    if (!services.users.has_password(1)) {
      std::cout << "警告: 内置管理员尚未设置口令。请先执行（服务可先停止）:\n"
                << "  XIAOTU_PASSWORD=<新口令> " << argv[0]
                << " --data <数据目录> --set-password admin" << std::endl;
      xiaotu::log_warn("内置管理员尚未设置口令");
    }

    while (!g_stop && http.serving()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    http.stop();
    xiaotu::log_info("退出");
    xiaotu::shutdown_logging();
    return 0;
  } catch (const std::exception& error) {
    xiaotu::log_error(std::string("启动失败: ") + error.what());
    std::cerr << "启动失败: " << error.what() << std::endl;
    xiaotu::shutdown_logging();
    return 1;
  }
}
