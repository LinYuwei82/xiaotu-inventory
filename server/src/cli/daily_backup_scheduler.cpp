#include "daily_backup_scheduler.h"

#include <chrono>
#include <exception>
#include <string>
#include <utility>

#include "xiaotu/backup.h"
#include "xiaotu/context.h"
#include "xiaotu/db.h"
#include "xiaotu/log.h"

namespace xiaotu::cli {

DailyBackupScheduler::DailyBackupScheduler(xiaotu::Db& db, std::filesystem::path data_dir,
                                           std::filesystem::path backup_dir)
    : db_(db), data_dir_(std::move(data_dir)), backup_dir_(std::move(backup_dir)) {}

DailyBackupScheduler::~DailyBackupScheduler() { stop(); }

void DailyBackupScheduler::start() { thread_ = std::thread([this] { loop(); }); }

void DailyBackupScheduler::stop() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    running_.store(false);
  }
  cv_.notify_all();
  if (thread_.joinable()) {
    thread_.join();
  }
}

bool DailyBackupScheduler::wait_for_first_check() {
  std::unique_lock<std::mutex> lock(mutex_);
  return !cv_.wait_for(lock, std::chrono::minutes(1), [this] { return !running_.load(); });
}

void DailyBackupScheduler::run_backup_check() {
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
}

void DailyBackupScheduler::wait_for_next_check() {
  std::unique_lock<std::mutex> lock(mutex_);
  cv_.wait_for(lock, std::chrono::minutes(30), [this] { return !running_.load(); });
}

void DailyBackupScheduler::loop() {
  xiaotu::set_system_context();
  while (running_.load()) {
    // 首检延时（方案：启动速度优化 P1-5）：先等 60s 再跑首次备份，
    // 避开启动期与首请求抢 DB/磁盘；「补当天备份」语义不变（下次启动仍会补）。
    if (!wait_for_first_check()) return;
    run_backup_check();
    wait_for_next_check();
  }
}

}  // namespace xiaotu::cli
