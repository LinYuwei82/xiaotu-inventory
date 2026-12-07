// 小兔进销存 Windows 桌面壳 —— 自动更新桥接层。
// 检测/状态由 core 引擎负责；下载、安装分流、旧状态迁移与结果读取分布在
// update_downloader、updater_store、updater_install、update_install_result。

#include "updater_win_internal.h"

#include <windows.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>

#include "host_contract.h"
#include "shell_paths.h"
#include "updater_support.h"
#include "win_encoding/encoding.h"
#include "xiaotu/log.h"
#include "xiaotu/update.h"

namespace fs = std::filesystem;

// ---- 二进制内构建号标记（供 guard.py 二次校验）
//
// 发布脚本 publish_windows.ps1 从 CMakeCache 读出 XIAOTU_BUILD 写入清单，
// guard.py 上传前扫描绿色包 / setup.exe 里的 EXE 字节，比对清单 build 与
// 本机构建号一致——防止脚本读错 CMakeCache 导致同版本反复提示。
// 这里放一条不会被 LTO 扔掉的静态字符串 "XIAOTU_BUILD=<digits>"。
#ifndef XIAOTU_BUILD_STR
#define STRINGIFY_(x) #x
#define STRINGIFY(x) STRINGIFY_(x)
#define XIAOTU_BUILD_STR STRINGIFY(XIAOTU_BUILD)
#endif
namespace {
constexpr const char kBuildStamp[] = "XIAOTU_BUILD=" XIAOTU_BUILD_STR;
constexpr const char* const kBuildStampRef = kBuildStamp;  // 防优化器丢弃
}  // namespace

namespace xiaotu::updater {
namespace {

bool interruptible_sleep(std::atomic<bool>& stop, int seconds) {
  for (int i = 0; i < seconds && !stop.load(); ++i) {
    std::this_thread::sleep_for(std::chrono::seconds(1));
  }
  return !stop.load();
}

std::string check_failure_code(const std::string& last_error) {
  if (last_error == "MANIFEST_JSON_INVALID") return "MANIFEST_PARSE_ERROR";
  if (last_error == "MANIFEST_SIGNATURE_INVALID") return "SIGNATURE_INVALID";
  if (last_error.rfind("MANIFEST_", 0) == 0) return "MANIFEST_INVALID";
  return "FETCH_FAILED";
}

struct InstallTarget {
  std::string version;
  std::int64_t build = 0;
  std::string url;
  std::string sha256;
  std::int64_t size = 0;
  std::string role;
};

InstallTarget install_target(const nlohmann::json& status) {
  return {
      status.value("version", ""),
      status.value("manifest_build", 0),
      status.value("manifest_setup_url", ""),
      status.value("manifest_sha256", ""),
      status.value("manifest_size", 0),
      status.value("manifest_artifact_role", ""),
  };
}

bool target_complete(const InstallTarget& target) {
  return !target.version.empty() && !target.url.empty() && !target.sha256.empty();
}

void complete(const xiaotu::updater::Completion& cb, const char* code,
              const std::string& detail = {}) {
  if (cb) cb(code, detail);
}

bool local_package_reusable(const InstallTarget& target, const fs::path& dest) {
  std::error_code ec;
  const bool exists = fs::exists(dest, ec);
  std::int64_t actual_size = 0;
  if (exists && !ec) actual_size = static_cast<std::int64_t>(fs::file_size(dest, ec));
  const std::string actual_sha = exists ? sha256_file(dest.wstring()) : "";
  return xiaotu::shell::download_reusable(exists, actual_size, target.size, actual_sha,
                                          target.sha256);
}

bool ensure_local_package(ShellDownloader& downloader, std::atomic<bool>& download_running,
                          const InstallTarget& target, const Completion& cb,
                          std::wstring* pkg_path) {
  // Inno 静默 / 绿色包手动通道需要本地包：已有文件通过复核（规则 2 等价物：
  // 存在 + 大小 + SHA256，防杀软隔离/截断）直接复用，否则补下载。
  const fs::path dest =
      fs::path(downloadDir()) /
      fs::path(win_encoding::utf8_to_wide(xiaotu::shell::basename_from_url(target.url)));
  if (local_package_reusable(target, dest)) {
    *pkg_path = dest.wstring();
    return true;
  }

  download_running = true;
  const bool ok = downloader.download(target.url, target.size, target.sha256,
                                     fs::path(downloadDir()));
  download_running = false;
  if (ok) {
    *pkg_path = dest.wstring();
    return true;
  }
  const std::string result = downloader.last_result();
  log_warn("更新：安装前补下载失败 " + downloader.last_error());
  complete(cb, result == "CANCELED" ? "CANCELED" : "FAILED", downloader.last_error());
  return false;
}

}  // namespace

UpdaterWin::UpdaterWin() : impl_(std::make_unique<Impl>()) {
  // 状态文件写在应用数据目录下；首次运行时该目录可能还不存在（load 会静默失败，反而
  // 让首查结果落不了盘）。
  xiaotu::shell::ensure_directory(xiaotu::shell::app_data_dir());
  xiaotu::EngineConfig cfg;
  cfg.platform = "windows";
  cfg.channel = "stable";
  // install_id 只用于灰度分桶：先给一个随机值，load() 读到落盘 id 会覆盖，
  // 首次运行生成的这个随引擎首次 persist 固定下来。
  cfg.install_id = generateUuid();
  // 旧壳行为对齐（§5.2）：checkNow 无手动冷却（引擎已移除该机制）；
  // 自动间隔 24h 兜底，实际节奏由本壳 autoCheckLoop 的 24h±2h 抖动 / 失败退避控制；
  // 旧 v2 路径不查 min_os，保持行为不变。
  cfg.auto_check_interval_seconds = 86400;
  cfg.ignore_min_os = true;
  cfg.public_key_base64 = XIAOTU_UPDATE_PUBKEY;
  // 安装版壳优先 setup，绿色版壳优先 portable.zip（清单缺省回落 setup）。
  impl_->artifact_prefs.portable = !isInstalledEdition();
  // 壳专属 relayup 源可用时优先清单里的 shell 产物（单文件替换）；
  // 没有 shell 产物或 relayup 不可用时按上面的 setup/portable 规则回落。
  std::string relayup_error;
  impl_->relayup_ok = xiaotu::shell::shell_relayup_configure(
      fs::path(xiaotu::shell::exe_directory()), fs::path(xiaotu::shell::app_data_dir()),
      impl_->relayup_cfg, relayup_error);
  if (!impl_->relayup_ok) {
    log_info("更新：relayup 壳通道不可用，回落 Inno / 绿色包：" + relayup_error);
  }
  impl_->artifact_prefs.shell = impl_->relayup_ok;
  // 绿色版：relayup 可用时优先 shell-tree 整树归档；安装版保持单文件 shell。
  impl_->artifact_prefs.shell_tree = impl_->relayup_ok && !isInstalledEdition();
  if (cfg.public_key_base64.empty()) {
    log_warn("更新：未配置 XIAOTU_UPDATE_PUBKEY，跳过 Ed25519 验签");
  }

  xiaotu::UpdateEngine::Deps deps;
  deps.transport = impl_.get();
  deps.clock = impl_.get();
  deps.store = impl_.get();
  // hasher / installer 留空：下载-校验-安装编排已移至壳（ShellDownloader +
  // run_install_flow），引擎的下载/安装管线不再被调用。
  impl_->engine = std::make_unique<xiaotu::UpdateEngine>(deps, std::move(cfg));
  // load() 内含：旧格式迁移、崩溃恢复（下载/安装中断回退）、
  // 已装覆盖的残留 pending 清理（1.0.4「装完仍提示待安装」回归点）。
  impl_->engine->load();
  // 壳下载器的进度文件：收敛下载中断/DONE 缺文件等遗留状态。
  impl_->downloader.load_persisted();
  // downloads 目录级保留：pending 与最近 N 个历史包保留，回收孤儿 .part。
  impl_->downloader.prune_downloads(fs::path(downloadDir()), keep_history_from_env());
}

UpdaterWin::~UpdaterWin() {
  auto_check_stop_ = true;
  if (auto_check_thread_.joinable()) auto_check_thread_.join();
  if (check_thread_.joinable()) check_thread_.join();
  if (download_thread_.joinable()) download_thread_.join();
  if (install_thread_.joinable()) install_thread_.join();
}

UpdaterWin& UpdaterWin::instance() {
  static UpdaterWin inst;
  return inst;
}

void UpdaterWin::start(const std::string& manifest_url, const std::string& channel) {
  {
    std::lock_guard<std::mutex> lock(url_mutex_);
    manifest_url_ = manifest_url;
  }
  if (manifest_url.empty()) return;
  impl_->engine->configure(manifest_url, channel);
  // 只启动一个自动检查线程：线程保存在成员里，析构时 join。重复调用 start 不会再起线程。
  if (auto_check_thread_.joinable()) return;
  auto_check_stop_ = false;
  auto_check_thread_ = std::thread([this] { autoCheckLoop(); });
}

void UpdaterWin::autoCheckLoop() {
  // 启动 30s 后首次检查
  if (!interruptible_sleep(auto_check_stop_, 30)) return;
  while (!auto_check_stop_) {
    std::string url;
    {
      std::lock_guard<std::mutex> lock(url_mutex_);
      url = manifest_url_;
    }
    if (url.empty()) break;

    // 只在 auto_check=true 时自动检查（开关位由引擎落盘，跨重启保持）
    const auto status = impl_->engine->status();
    if (!status.value("auto_check", true) || !status.value("enabled", true)) {
      if (!interruptible_sleep(auto_check_stop_, 60)) break;
      continue;
    }

    // 与手动检查共用 check_running_ 门闩：用户正在手动检查时跳过本轮，
    // 避免两个线程同时改引擎状态。doCheck 在本线程同步跑，下面的失败计数才可靠。
    if (!check_running_.exchange(true)) {
      doCheck(nullptr);  // 后台，回调为空
      check_running_ = false;
    }

    // 与 macOS 壳 / core 同一口径：失败按 1 分钟 → 10 分钟 → 1 小时退避，
    // 成功一次即回到 24h±2h。否则清单 404 时仍按天重试，界面会长时间停在旧状态。
    const int failures = impl_->engine->status().value("consecutive_failures", 0);
    int wait = 86400;
    if (failures > 0) {
      wait = static_cast<int>(xiaotu::check_retry_delay(failures));
    } else {
      wait += (rand() % 4 - 2) * 3600;
    }
    if (!interruptible_sleep(auto_check_stop_, wait)) break;
  }
}

void UpdaterWin::checkNow(Completion cb) {
  // 网络检查最长可达 15s 连接 + 60s 接收，绝不能在 UI 线程同步跑，
  // 否则点一下「检查更新」整个窗口就假死。这里只负责起后台线程。
  if (check_running_.exchange(true)) {
    if (cb) cb("NO_UPDATE", "");  // 已有检查在跑，本轮按无更新返回
    return;
  }
  try {
    std::lock_guard<std::mutex> lock(thread_mutex_);
    if (check_thread_.joinable()) check_thread_.join();
    check_thread_ = std::thread([this, cb] {
      doCheck(cb);
      check_running_ = false;
    });
  } catch (const std::system_error&) {
    check_running_ = false;
    if (cb) cb("NO_UPDATE", "THREAD_START_FAILED");
  }
}

void UpdaterWin::doCheck(const Completion& cb) {
  std::string url;
  {
    std::lock_guard<std::mutex> lock(url_mutex_);
    url = manifest_url_;
  }
  if (url.empty()) {
    if (cb) cb("UPDATE_UNAVAILABLE", "未配置清单地址");
    return;
  }

  const bool judged = impl_->engine->check(/*manual=*/true, impl_->artifact_prefs);
  const auto status = impl_->engine->status();
  const std::string last_result = status.value("last_result", "");
  const std::string last_error = status.value("last_error", "");

  if (!judged) {
    if (cb) cb(check_failure_code(last_error), last_error);
    return;
  }

  // 规则 1 承接（见 update_download_core.h）：清单上的待更新版本变化
  //（装完/跳过/无更新/清单换了新包）→ 删掉已下载旧包并重置。
  impl_->downloader.sync_with_manifest(!status.value("manifest_setup_url", "").empty(),
                                       status.value("manifest_sha256", ""));
  // 判定码映射（§5.4）：可用更新回版本号；其余「无更新」类（含已跳过、
  // 灰度未命中、通道不符）统一 NO_UPDATE，与旧壳前端文案一致。
  if (last_result != xiaotu::host::kCodeUpdateAvailable) {
    if (cb) cb("NO_UPDATE", "");
    return;
  }
  // 与 macOS 壳对齐：prefetch 开启时检出更新即后台预取（无头会话/无人
  // 点面板也能走通 下载→验签→安装链路），安装仍须用户显式确认。
  // downloadUpdate 自带并发与状态防护，重复触发返回 ALREADY_RUNNING。
  if (impl_->downloader.prefetch()) downloadUpdate(nullptr);
  if (cb) cb(xiaotu::host::kCodeUpdateAvailable, status.value("version", ""));
}

void UpdaterWin::downloadWorker(const Completion& cb, const std::string& url,
                                const std::string& sha, std::int64_t size) {
  // ShellDownloader 内含复用判定与 SHA256 校验（规则 2 等价物）。
  const bool ok = impl_->downloader.download(url, size, sha, fs::path(downloadDir()));
  download_running_ = false;
  if (ok) {
    log_info("更新：下载完成并通过 SHA256 校验");
    if (cb) cb("DOWNLOADED", "");
    return;
  }
  if (impl_->downloader.last_result() == "CANCELED") {
    if (cb) cb("CANCELED", "");
    return;
  }
  log_warn("更新：下载失败 " + impl_->downloader.last_error());
  if (cb) cb("FAILED", impl_->downloader.last_error());
}

void UpdaterWin::downloadUpdate(Completion cb) {
  std::lock_guard<std::mutex> lock(thread_mutex_);
  if (download_running_ || impl_->downloader.running()) {
    complete(cb, "ALREADY_RUNNING");
    return;
  }
  // 引擎收缩后不再管 pending；只要清单给出待更新包（url+sha 齐备）即可下载。
  const auto status = impl_->engine->status();
  const std::string url = status.value("manifest_setup_url", "");
  const std::string sha = status.value("manifest_sha256", "");
  const std::int64_t size = status.value("manifest_size", 0);
  if (status.value("version", "").empty() || url.empty() || sha.empty()) {
    log_warn("更新：下载被拒，没有待更新版本");
    complete(cb, xiaotu::host::kCodeNoPendingUpdate);
    return;
  }

  // 上一轮线程已结束但还没回收：先 join，再复用成员（不能 detach，否则析构时可能访问已销毁的 this）。
  if (download_thread_.joinable()) download_thread_.join();
  download_running_ = true;
  try {
    download_thread_ = std::thread([this, cb, url, sha, size] {
      downloadWorker(cb, url, sha, size);
    });
  } catch (const std::system_error&) {
    download_running_ = false;
    complete(cb, "FAILED", "THREAD_START_FAILED");
  }
}

void UpdaterWin::cancelPrefetch(Completion cb) {
  if (!download_running_) {
    complete(cb, "NOT_RUNNING");
    return;
  }
  // 置取消标志，下载执行体的分块回调读到后中断；半截文件由 ShellDownloader 删除（规则 3）。
  impl_->downloader.cancel();
  if (cb) cb("CANCELED", "");
}

void UpdaterWin::installUpdate(Completion cb) {
  // 与 macOS（Sparkle）单入口对齐：包还没下载时先补下载再安装。
  // 整包 SHA256 与拉起 setup 都可能耗时，全部放后台线程，UI 只等封送回来的结果。
  std::lock_guard<std::mutex> lock(thread_mutex_);
  if (install_running_) {
    complete(cb, "ALREADY_RUNNING");
    return;
  }
  if (install_thread_.joinable()) install_thread_.join();
  install_running_ = true;
  try {
    install_thread_ = std::thread([this, cb] {
      installWorker(cb);
      install_running_ = false;
    });
  } catch (const std::system_error&) {
    install_running_ = false;
    complete(cb, "OPEN_FAILED", "THREAD_START_FAILED");
  }
}

void UpdaterWin::installWorker(const Completion& cb) {
  // 后台预取正在跑：等它结束，成功就直接用它的产物，不再重复下载。
  while (download_running_) std::this_thread::sleep_for(std::chrono::milliseconds(300));

  const InstallTarget target = install_target(impl_->engine->status());
  if (!target_complete(target)) {
    complete(cb, xiaotu::host::kCodeNoPendingUpdate);
    return;
  }

  const bool relayup_channel = target.role == "shell-tree" || target.role == "shell";
  std::wstring pkg_path;
  if (!relayup_channel &&
      !ensure_local_package(impl_->downloader, download_running_, target, cb, &pkg_path)) {
    return;
  }
  run_install_flow(cb, target.role, pkg_path, target.version, target.build);
}

void UpdaterWin::setOptions(bool auto_check, bool prefetch, Completion cb) {
  // enabled 恒为 true：旧壳没有关总开关的入口，start() 即启用。
  // prefetch（后台预取开关）已随下载编排归壳，随下载状态落盘；引擎只管检测开关。
  impl_->downloader.set_prefetch(prefetch);
  impl_->engine->set_options(true, auto_check);
  if (cb) cb(xiaotu::host::kCodeUpdated, "");
}

std::string UpdaterWin::statusJson() const {
  // 引擎只产出检测/调度状态（IDLE/CHECKING/UPDATE_AVAILABLE/FAILED）；
  // 下载阶段（DOWNLOADING/DONE 与 bytes_*/pending_*/last_result）由
  // ShellDownloader 合并补齐，键名与前端契约保持不变。
  nlohmann::json j = nlohmann::json::parse(impl_->engine->status_json(), nullptr, false);
  if (j.is_discarded() || !j.is_object()) j = nlohmann::json::object();
  impl_->downloader.status_patch(j);
  return j.dump(2);
}

void UpdaterWin::checkMinSupportedVersion(Completion cb) {
  // 简单实现：当前 shell 不直接查 health endpoint；让前端调壳内服务端的 /api/health
  // 或在 shell 里加一个直连。暂留 TODO。
  if (cb) cb(xiaotu::host::kCodeUnavailable, "checkMinSupportedVersion 未实现");
}

}  // namespace xiaotu::updater
