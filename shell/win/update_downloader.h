#pragma once

// 壳自管下载执行体（引擎收缩为「检测 + 状态」后，下载-校验编排移交壳侧）。
//
// 职责（引擎五条内置规则中与下载相关部分的承接点）：
//   - WinHTTP 分块下载 + .part 原子改名 + 失败删半截文件（规则 3）；
//   - SHA256 校验（BCrypt），下载完成后与复用判定共用 download_reusable（规则 2）；
//   - 进度节流落盘 updater_download.json（规则 4），重启后恢复；
//   - sync_with_manifest 承接规则 1：清单 sha 变化 → 删旧文件重置。
//
// 本类是同步执行体：由 UpdaterWin 的下载线程调用 download()，取消经 cancel()。
// 状态快照经 status_patch 合并进 statusJson（键名与引擎旧契约一致，前端无感）。

#include <atomic>
#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>

#include "update_download_core.h"

#include <nlohmann/json.hpp>

namespace xiaotu::updater {

using xiaotu::shell::DownloadPhase;  // 壳侧下载阶段枚举（定义见 update_download_core.h）

// HTTP GET：on_chunk 为空时整体读进 out_body（拉清单）；非空时逐块回调
// （返回 false = 取消），out_body 不累积（下载安装包逐块写盘）。
// total_bytes 带回 Content-Length（服务器未返回时为 0）。err_code/detail 沿用
// 旧壳 "CODE:detail" 口径。winhttp_get 与 sha256_file 也供 updater_win.cpp
// 的清单拉取与安装前复核使用。
bool winhttp_get(const std::string& url, std::string& out_body, std::string& err_code,
                 std::string& err_detail, std::int64_t* total_bytes = nullptr,
                 const std::function<bool(const std::string& chunk)>& on_chunk = nullptr);

// BCrypt SHA256（小写 hex）；失败返回空串。
std::string sha256_file(const std::wstring& path);

class ShellDownloader {
 public:
  // load_persisted：读 updater_download.json 并收敛（RUNNING→IDLE、
  // DONE 但文件丢失或大小/SHA256 不符→删坏文件回 IDLE）。构造后在 ensure_directory 之后调用。
  void load_persisted();

  // 同步下载（含复用）：本地已有文件通过 download_reusable 判定时直接置 DONE
  // 返回 true，不重复下载。返回 false 时 phase 为 kFailed / kCanceled。
  bool download(const std::string& url, std::int64_t expect_size,
                const std::string& expect_sha256, const std::filesystem::path& download_dir);

  // 置取消标志：下载线程的分块回调读到后中断，半截文件由本类删除。
  void cancel();

  // 引擎规则 1 承接：清单上的待更新版本变化（sha 不同 / 无待更新）→
  // 删掉已下载文件并重置为 IDLE。
  void sync_with_manifest(bool have_pending, const std::string& manifest_sha256);

  // 把下载状态合并进引擎 status JSON（原地修改）：
  // kRunning→state=DOWNLOADING、kDone→state=DONE、kFailed→state=FAILED，
  // 并补 bytes_done / bytes_total / pending_path / pending_size / last_result。
  // kIdle 不改写（引擎状态为准）。
  void status_patch(nlohmann::json& j) const;

  bool running() const { return phase_.load() == DownloadPhase::kRunning; }
  // 最近一次下载结果（download 返回 false 时供调用方区分 CANCELED / FAILED）。
  std::string last_result() const;
  std::string last_error() const;

  // 后台预取开关（设置页）：随下载编排归壳，随下载状态落盘；引擎不再持有。
  void set_prefetch(bool v);
  bool prefetch() const;

  // 下载目录保留策略（规则见 update_download_core.h）：只清理可识别安装包与
  // .part；pending 及其 .part 保留；历史包保留最近 keep_history 个；回收 dest
  // 已丢失的孤儿 .part。状态文件损坏 / pending_path 不在目录内时整轮跳过并
  // 写日志；任何失败只记日志，不阻断启动或安装。返回是否实际执行了清理。
  bool prune_downloads(const std::filesystem::path& download_dir, int keep_history);

 private:
  std::filesystem::path state_path() const;
  void persist_locked();  // 调用方需持 mutex_
  void restore_fields_locked(const nlohmann::json& j);
  bool converge_restored_state_locked();
  void migrate_prefetch_locked();
  bool restore_done_valid_locked(bool* existed) const;
  void reset_invalid_done_locked(bool existed);
  void mark_reused_locked(const std::filesystem::path& dest, std::int64_t actual_size,
                          std::int64_t expect_size, const std::string& expect_sha256);
  void start_transfer_locked(std::int64_t expect_size);
  bool handle_chunk(FILE* file, const std::string& chunk, std::int64_t* downloaded,
                    std::int64_t* total, std::int64_t* last_persist_epoch);
  bool transfer_file(const std::string& url, const std::filesystem::path& dest,
                     const std::wstring& dest_w, const std::wstring& part_w,
                     std::int64_t expect_size, const std::string& expect_sha256);
  bool verify_downloaded_file(const std::filesystem::path& dest,
                              const std::wstring& dest_w, std::int64_t expect_size,
                              const std::string& expect_sha256,
                              std::int64_t* actual_size);
  void fail_download_locked(const std::string& result, const std::string& error);
  void fail_network_locked(const std::string& code, const std::string& detail, bool canceled);
  void mark_downloaded_locked(const std::filesystem::path& dest, std::int64_t actual_size,
                              std::int64_t expect_size, const std::string& expect_sha256);

  std::atomic<DownloadPhase> phase_{DownloadPhase::kIdle};
  std::atomic<bool> cancel_flag_{false};

  // 状态文件损坏（load_persisted 判定）：此时 pending 记录不可信，跳过目录清理。
  bool state_corrupt_ = false;

  // 状态字段由 mutex_ 保护（download 线程写、status_patch 读）。
  mutable std::mutex mutex_;
  std::int64_t bytes_done_ = 0;
  std::int64_t bytes_total_ = 0;
  std::string pending_path_;   // UTF-8 窄串，与引擎旧 pending_path 口径一致
  std::int64_t pending_size_ = 0;
  std::string downloaded_sha256_;
  std::string last_result_;
  std::string last_error_;
  bool prefetch_ = true;
};

// 历史安装包保留个数：默认 1，可用环境变量
// XIAOTU_SHELL_DOWNLOAD_KEEP_HISTORY 覆盖（夹在 0..20）。
int keep_history_from_env();

}  // namespace xiaotu::updater
