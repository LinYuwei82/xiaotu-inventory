#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include "xiaotu/context.h"
#include "xiaotu/http_server.h"
#include "xiaotu/update.h"
#include "xiaotu/update_install.h"
#include "xiaotu/update_service.h"

namespace xiaotu {
namespace {

// 后台下载线程访问的任务状态：集中传引用，避免把 HttpServer 私有成员暴露给自由函数。
struct UpdateJobRefs {
  std::mutex& mutex;
  std::condition_variable& cv;
  std::string& state;
  std::string& code;
  std::string& message;
  std::string& file;
  std::uintmax_t& bytes;
  std::string& at;
};

void finish_canceled(UpdateJobRefs& job, bool stopping) {
  std::lock_guard<std::mutex> lock(job.mutex);
  job.state = "canceled";
  job.code = "UPDATE_DOWNLOAD_CANCELED";
  job.message = stopping ? "服务正在停止，已中止后台下载" : "已取消下载";
  job.file.clear();
  job.bytes = 0;
  job.at = now_text();
}

// 下载函数内部已识别取消：沿用其错误码与提示，不再自动重试。
void store_canceled_result(UpdateJobRefs& job, const UpdatePackageResult& downloaded) {
  std::lock_guard<std::mutex> lock(job.mutex);
  job.state = "canceled";
  job.code = downloaded.error_code;
  job.message = downloaded.error_message;
  job.file.clear();
  job.bytes = 0;
  job.at = now_text();
}

void store_download_result(UpdateJobRefs& job, const UpdatePackageResult& downloaded, int attempt,
                           bool retry) {
  std::lock_guard<std::mutex> lock(job.mutex);
  job.state = downloaded.ok ? "done" : "failed";
  job.code = downloaded.error_code;
  job.message = downloaded.ok ? "下载并校验通过" : downloaded.error_message;
  job.file = downloaded.ok ? downloaded.path.filename().string() : std::string();
  job.bytes = downloaded.bytes;
  job.at = now_text();
  // 自动预下载失败时最多再退避重试 2 次；手动下载保持原有的一次性行为。
  if (!downloaded.ok && retry && attempt < 3) {
    job.state = "running";
    job.message = "第 " + std::to_string(attempt) +
                  " 次下载失败，稍后自动重试：" + downloaded.error_message;
  }
}

// 退避等待；被停止/取消唤醒时写入取消状态并返回 true。
bool wait_for_retry(UpdateJobRefs& job, const std::atomic<bool>& stopping,
                    const std::atomic<bool>& cancel, int attempt) {
  const auto backoff = attempt == 1 ? std::chrono::seconds(60)
                                    : std::chrono::seconds(600);
  std::unique_lock<std::mutex> lock(job.mutex);
  if (!job.cv.wait_for(lock, backoff,
                       [&stopping, &cancel] { return stopping.load() || cancel.load(); })) {
    return false;
  }
  job.state = "canceled";
  job.code = "UPDATE_DOWNLOAD_CANCELED";
  job.message = stopping.load() ? "服务正在停止，已中止后台下载" : "已取消下载";
  job.file.clear();
  job.bytes = 0;
  job.at = now_text();
  return true;
}

void run_update_download_job(UpdateJobRefs job, const std::atomic<bool>& stopping,
                             const std::atomic<bool>& cancel, const UpdateSettings& settings,
                             const std::string& manifest_file, const UpdateManifest& manifest,
                             const std::filesystem::path& directory, bool retry) {
  for (int attempt = 1; attempt <= 3; ++attempt) {
    if (stopping.load() || cancel.load()) {
      finish_canceled(job, stopping.load());
      return;
    }
    const UpdatePackageResult downloaded = download_update_package(
        settings, manifest_file, manifest, directory, &cancel);
    if (downloaded.error_code == "UPDATE_DOWNLOAD_CANCELED") {
      store_canceled_result(job, downloaded);
      return;
    }
    store_download_result(job, downloaded, attempt, retry);
    if (downloaded.ok || !retry || attempt >= 3) {
      return;
    }
    if (wait_for_retry(job, stopping, cancel, attempt)) {
      return;
    }
  }
}

}  // namespace

bool HttpServer::start_update_download(const UpdateSettings& settings,
                                       const std::string& manifest_file,
                                       const UpdateManifest& manifest, bool retry) {
  if (stopping_.load()) {
    return false;
  }
  std::thread previous;
  {
    std::lock_guard<std::mutex> lock(update_job_mutex_);
    if (stopping_.load() || update_job_state_ == "running") {
      return false;
    }
    previous = std::move(update_job_thread_);
    update_job_cancel_ = false;
    update_job_state_ = "running";
    update_job_code_.clear();
    update_job_message_.clear();
    update_job_file_.clear();
    update_job_bytes_ = 0;
    update_job_at_ = now_text();
  }
  // 先解锁再 join，避免上一轮线程收尾时还在等锁。
  if (previous.joinable()) {
    previous.join();
  }
  const std::filesystem::path directory = update_download_dir();
  update_job_thread_ = std::thread([this, settings, manifest_file, manifest, directory, retry]() {
    set_system_context();
    UpdateJobRefs job{update_job_mutex_,  update_job_cv_,     update_job_state_,
                      update_job_code_,  update_job_message_, update_job_file_,
                      update_job_bytes_, update_job_at_};
    run_update_download_job(job, stopping_, update_job_cancel_, settings, manifest_file, manifest,
                            directory, retry);
  });
  return true;
}

}  // namespace xiaotu
