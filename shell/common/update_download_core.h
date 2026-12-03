#pragma once

// 壳自管下载的纯逻辑部分：阶段名、复用判定、进度落盘节流与目标路径推导。
// 不依赖任何平台头（mac / Linux 都能编译，ctest 直接覆盖）；平台执行体在
// shell/win/update_downloader（WinHTTP + BCrypt）。mac 安装归 Sparkle，无自研
// 下载，不使用本文件。
//
// 背景：更新引擎收缩为「检测 + 状态」后，下载-校验-安装的编排移交壳侧。
// 引擎原有五条内置规则中与下载相关的部分在这里等价承接：
//   规则 1（清单 sha 变化作废旧包）→ 壳 sync_with_manifest
//   规则 2（安装前重校验）        → download_reusable（存在 + 大小 + sha）
//   规则 3（失败删半截文件）      → 下载执行体（update_downloader）
//   规则 4（进度节流落盘）        → should_persist_progress（≥1s 一次）

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace xiaotu::shell {

// 壳侧下载阶段；独立于引擎状态机，由壳合并进 statusJson 的 state 键
// （DOWNLOADING / DONE 由壳产生，引擎只产生 IDLE/CHECKING/UPDATE_AVAILABLE/FAILED）。
enum class DownloadPhase {
  kIdle,      // 无下载任务（或下载文件已被清理）
  kRunning,   // 下载中
  kDone,      // 已下载并通过 SHA256 校验，待安装
  kFailed,    // 下载 / 校验失败（CANCELED 也记 FAILED，last_result 区分）
  kCanceled,  // 用户取消（落盘后重启按 kIdle 恢复，可立即重下）
};

const char* download_phase_name(DownloadPhase phase);
bool download_phase_from_name(std::string_view name, DownloadPhase& out);

// 本地文件复用判定（引擎规则 2 的等价物）：文件存在，且清单声明的每项都匹配
// ——expect_size>0 时大小必须一致；expect_sha 非空时 sha 必须一致（大小写不
// 敏感）；两项都声明时都要过。两项都未知（size<=0 且 sha 空）拒绝复用。
bool download_reusable(bool file_exists, std::int64_t actual_size, std::int64_t expect_size,
                       const std::string& actual_sha256, const std::string& expect_sha256);

// 恢复残留 DONE 时的校验（规则 2 的恢复侧）：落盘的 pending_size /
// downloaded_sha256 就是当初下载完成时校验通过的基准。文件存在且记录项都匹配
// 才保留 DONE；任一不符（或文件已丢）都应删掉坏文件并回 IDLE 重下，否则
// 下载执行体会因 phase 不是 IDLE 拒绝重新下载，安装只能卡在 FAILED。
bool download_done_state_valid(bool file_exists, std::int64_t actual_size,
                               const std::string& actual_sha256,
                               std::int64_t recorded_size,
                               const std::string& recorded_sha256);

// 进度落盘节流：同一秒内不重复写盘。逐块 64KB 都写一次状态文件会在杀软
// 机器上把下载拖成龟速；内存进度照常更新，落盘最多每秒一次。
bool should_persist_progress(std::int64_t now_epoch, std::int64_t last_persist_epoch);

// URL → 文件名（去 query/fragment；末段为空时兜底 update.pkg）。与引擎旧约定
// （download_dir + basename_from_url）完全一致，旧版本已下载的文件升级后无需
// 重下。返回窄串由平台层自行转宽拼接路径（Windows 上避免 ACP 转换陷阱）。
std::string basename_from_url(const std::string& url);

// ---- 下载目录保留策略（目录级） ----
// 壳侧 downloads 目录长期堆积历史安装包的回收规则（纯逻辑，平台层负责执行删除）：
//   - 只处理「能识别的安装包」与 .part，其余文件与目录一律跳过，避免误删用户
//     或其它进程放进去的东西；
//   - 当前 pending（updater_download.json 记录的 dest）及其同名 .part 一律保留，
//     不论它是否属于历史包；
//   - 其余历史安装包按 mtime 从新到旧保留最近 keep_history 个，其余删除
//     （被删包的 .part 一并删除）；
//   - 孤儿 .part（去掉 .part 后的 dest 已不存在，且不被 pending 引用）回收；
//     dest 仍在的 .part 不动（下载尚未完成但宿主仍在）。
bool is_recognized_install_package(std::string_view name);

struct DownloadDirEntry {
  std::string name;              // 文件名（UTF-8，不含目录）
  bool is_directory = false;
  std::int64_t mtime_epoch = 0;  // 秒；未知填 0（排序视为最旧）
};

struct RetentionPlan {
  std::vector<std::string> remove;  // 应删除的文件名
  std::vector<std::string> keep;    // 明确保留的识别项（含 pending，便于日志）
};

// pending_name 为空表示无 pending；keep_history < 0 按 0 处理。
RetentionPlan plan_download_retention(const std::vector<DownloadDirEntry>& entries,
                                      const std::string& pending_name, int keep_history);

}  // namespace xiaotu::shell
