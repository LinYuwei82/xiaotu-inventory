#include <chrono>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <random>
#include <string>
#include <system_error>
#include <thread>

#include "xiaotu/context.h"
#include "xiaotu/http_server.h"
#include "xiaotu/log.h"
#include "xiaotu/update_install.h"
#include "xiaotu/update_service.h"

namespace xiaotu {

UpdateQuery HttpServer::self_update_query() const {
  UpdateQuery query;
  query.version = info_.version;
  query.build = current_build_number();
  query.channel = info_.update_channel.empty() ? "stable" : info_.update_channel;
#if defined(_WIN32)
  query.platform = "windows";
#elif defined(__APPLE__)
  query.platform = "macos";
#else
  query.platform = "linux";
#endif
  query.schema_version = services_.db.schema_version();
  query.api_version = current_api_version();
  // min_os 描述桌面客户端的最低系统版本，与服务端所在机器无关。
  query.ignore_min_os = true;
  // 服务端灰度分桶需要稳定的 install_id：同数据目录视为同一安装。
  query.install_id = "server:" + info_.data_dir;
  return query;
}

UpdateSettings HttpServer::update_settings() const {
  UpdateSettings settings;
  settings.manifest_file = info_.update_manifest_file;
  settings.manifest_url = info_.update_manifest_url;
  if (!settings.manifest_url.empty()) {
    // 远端清单缓存放在 updates/manifest/<channel>/ 下：remove_update_packages 只清理
    // updates/ 顶层的安装包，不会误删子目录里的清单。
    const std::string channel =
        info_.update_channel.empty() ? "stable" : info_.update_channel;
    settings.manifest_cache_file =
        (std::filesystem::path(info_.data_dir) / "updates" / "manifest" / channel /
         "manifest.json")
            .string();
  }
  settings.channel = info_.update_channel;
  settings.min_supported_version = info_.update_min_supported_version;
  settings.rollout_percent = info_.update_rollout_percent;
  settings.public_key_file = info_.update_public_key_file;
  settings.verifier_python = info_.update_verifier_python;
  settings.verifier_script = info_.update_verifier_script;
  return settings;
}

std::filesystem::path HttpServer::update_download_dir() const {
  return std::filesystem::path(info_.data_dir) / "updates";
}

void HttpServer::start_update_scheduler() {
  // 单机版的自动检查由 macOS 壳负责；这里只服务网络版，避免同一进程双份检查。
  if (info_.mode != "server" || !info_.update_auto_check ||
      (info_.update_manifest_file.empty() && info_.update_manifest_url.empty())) {
    return;
  }
  update_scheduler_thread_ = std::thread([this] { update_scheduler_loop(); });
}

namespace {

bool package_is_cached(const std::filesystem::path& directory, const UpdateManifest& manifest) {
  const std::filesystem::path package = update_package_path(directory, manifest);
  std::error_code exists_error;
  return std::filesystem::exists(package, exists_error) &&
         (manifest.size <= 0 ||
          (std::filesystem::file_size(package, exists_error) ==
           static_cast<std::uintmax_t>(manifest.size)));
}

}  // namespace

void HttpServer::update_scheduler_loop() {
  set_system_context();
  using namespace std::chrono;
  std::mt19937 rng(static_cast<std::mt19937::result_type>(
      steady_clock::now().time_since_epoch().count()));
  // 首轮与单机版保持一致：启动后 30 秒再检查，避免和启动阶段的初始化抢资源。
  auto delay = seconds(30);
  std::unique_lock<std::mutex> lock(update_scheduler_mutex_);
  while (!stopping_.load()) {
    if (update_scheduler_cv_.wait_for(lock, delay, [this] { return stopping_.load(); })) {
      return;
    }
    lock.unlock();
    try {
      const UpdateSettings settings = update_settings();
      if (!settings.manifest_file.empty() || !settings.manifest_url.empty()) {
        const UpdateCheckResult result =
            check_for_update(settings, self_update_query(),
                             static_cast<std::int64_t>(std::time(nullptr)));
        if (!result.manifest_ok) {
          log_warn("更新：后台自动检查未通过（" + result.error_code + "）" +
                   result.error_message);
        } else if (!result.decision.update_available) {
          log_info("更新：后台自动检查完成，当前已是最新");
          // 已是最新：清掉历史安装包回收磁盘。持锁操作，避免与手动下载并发删到正在写的文件。
          std::lock_guard<std::mutex> job_lock(update_job_mutex_);
          if (update_job_state_ != "running") {
            if (update_job_state_ == "done") {
              update_job_state_ = "idle";
              update_job_code_.clear();
              update_job_message_.clear();
              update_job_file_.clear();
              update_job_bytes_ = 0;
              update_job_at_ = now_text();
            }
            remove_update_packages(update_download_dir());
          }
        } else {
          log_info("更新：后台自动检查发现新版本 " + result.manifest.version + "（build " +
                   std::to_string(result.manifest.build) + "）");
          if (info_.update_prefetch && !stopping_.load()) {
            // 同版本安装包已经下载并校验过就不再重复拉一遍；文件只会在校验通过后保留。
            const std::filesystem::path directory = update_download_dir();
            if (package_is_cached(directory, result.manifest)) {
              log_info("更新：本地已有同版本安装包，跳过后台下载");
              // 只保留当前待装包，清掉切换版本后遗留的旧包。
              std::lock_guard<std::mutex> job_lock(update_job_mutex_);
              if (update_job_state_ != "running") {
                remove_update_packages(directory, update_package_path(directory, result.manifest));
              }
            } else {
              start_update_download(settings, result.manifest_path, result.manifest, true);
            }
          }
        }
      }
    } catch (const std::exception& error) {
      log_warn(std::string("更新：后台自动检查异常：") + error.what());
    }
    lock.lock();
    // 24h ± 2h：与单机版相同的抖动规则，避免多台服务器同时拉清单。
    const int jitter = static_cast<int>(rng() % (2 * 7200 + 1)) - 7200;
    delay = seconds(86400 + jitter);
  }
}

}  // namespace xiaotu
