#pragma once

#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <thread>

namespace xiaotu {
class Db;
}

namespace xiaotu::cli {

// 进程内每日备份：启动时检查一次，之后每 30 分钟检查一次。
// 单机版不常驻也没关系，下次启动会补上当天缺失的备份；与外部 cron 并发时由目录锁互斥。
class DailyBackupScheduler {
 public:
  DailyBackupScheduler(xiaotu::Db& db, std::filesystem::path data_dir,
                       std::filesystem::path backup_dir);
  ~DailyBackupScheduler();

  DailyBackupScheduler(const DailyBackupScheduler&) = delete;
  DailyBackupScheduler& operator=(const DailyBackupScheduler&) = delete;

  void start();
  void stop();

 private:
  void loop();
  bool wait_for_first_check();
  void run_backup_check();
  void wait_for_next_check();

  xiaotu::Db& db_;
  std::filesystem::path data_dir_;
  std::filesystem::path backup_dir_;
  std::thread thread_;
  std::mutex mutex_;
  std::condition_variable cv_;
  std::atomic<bool> running_{true};
};

}  // namespace xiaotu::cli
