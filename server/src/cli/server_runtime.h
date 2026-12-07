#pragma once

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "cli_options.h"
#include "xiaotu/config.h"
#include "xiaotu/db.h"
#include "xiaotu/log.h"

namespace xiaotu {
class InstanceLock;
class Services;
}

namespace xiaotu::cli {

struct BootTiming {
  std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();

  long long elapsed_ms() const;
};

struct RuntimeConfig {
  std::filesystem::path data_dir;
  std::filesystem::path config_path;
  bool config_loaded = false;
  std::filesystem::path database_path;
  std::filesystem::path backup_dir;
  std::filesystem::path log_dir;
  xiaotu::LogOptions log_options;
  std::string listen;
  int port = 8080;
  std::string data_dir_warning;
  xiaotu::ConfigValues file_config;
};

// 命令行 > 环境变量 > config.toml > 内置默认；同时完成目录创建与日志初始化。
RuntimeConfig load_runtime_config(const Options& options, BootTiming& timing);

void detect_data_dir_warning(RuntimeConfig& runtime);
void print_startup_banner(const Options& options, const RuntimeConfig& runtime);

enum class InstanceLockStatus { acquired, another_instance, restore_denied };

// 备份/每日备份/partner 预览不参与锁；restore 抢锁失败使用专属提示与退出码。
InstanceLockStatus acquire_instance_lock(const Options& options, const RuntimeConfig& runtime,
                                         xiaotu::InstanceLock& lock);

bool network_edition_allowed(const Options& options);

class DatabaseSession {
 public:
  DatabaseSession(const RuntimeConfig& runtime, BootTiming& timing);
  ~DatabaseSession();

  DatabaseSession(const DatabaseSession&) = delete;
  DatabaseSession& operator=(const DatabaseSession&) = delete;

  xiaotu::Db& db() { return *db_; }
  xiaotu::Services& services() { return *services_; }

  void migrate_and_prepare_services(const RuntimeConfig& runtime, bool database_existed,
                                    BootTiming& timing);

 private:
  void repair_credit_mirror();
  void start_credit_mirror_repair(bool synchronous);

  std::unique_ptr<xiaotu::Db> db_;
  std::thread repair_thread_;
  std::unique_ptr<xiaotu::Services> services_;
};

std::vector<std::string> capture_launch_args(int argc, char** argv);

}  // namespace xiaotu::cli
