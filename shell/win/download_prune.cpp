#include "download_prune.h"

#include <windows.h>

#include <chrono>
#include <cstdlib>
#include <exception>
#include <system_error>
#include <utility>
#include <vector>

#include "update_download_core.h"
#include "win_encoding/encoding.h"
#include "xiaotu/log.h"

namespace fs = std::filesystem;

namespace xiaotu::updater {
namespace {

// 文件 mtime → Unix 秒；读不到按 0（最旧）处理，只影响历史包保留排序。
std::int64_t file_mtime_epoch(const fs::path& path) {
  std::error_code ec;
  const auto ftime = fs::last_write_time(path, ec);
  if (ec) return 0;
  const auto sys = std::chrono::system_clock::now() + (ftime - fs::file_time_type::clock::now());
  return std::chrono::duration_cast<std::chrono::seconds>(sys.time_since_epoch()).count();
}

bool resolve_direct_pending(const fs::path& dir, const std::string& pending_path,
                            fs::path* pending_file) {
  if (pending_path.empty()) return true;
  std::error_code ec;
  const fs::path recorded = win_encoding::path_from_utf8(pending_path);
  const fs::path recorded_norm = fs::weakly_canonical(recorded, ec);
  const fs::path dir_norm = fs::weakly_canonical(dir, ec);
  if (ec || _wcsicmp(recorded_norm.parent_path().c_str(), dir_norm.c_str()) != 0) {
    log_warn("更新：pending_path 不在 downloads 目录内，跳过清理：" + pending_path);
    return false;
  }
  *pending_file = recorded_norm.filename();
  return true;
}

bool collect_entries(const fs::path& dir,
                     std::vector<xiaotu::shell::DownloadDirEntry>* entries) {
  std::error_code ec;
  fs::directory_iterator it(dir, ec);
  if (ec) {
    log_warn("更新：读取 downloads 目录失败，跳过清理：" + ec.message());
    return false;
  }
  for (const auto& item : it) {
    std::error_code item_ec;
    xiaotu::shell::DownloadDirEntry entry;
    entry.name = win_encoding::wide_to_utf8(item.path().filename().wstring());
    entry.is_directory = item.is_directory(item_ec);
    if (!entry.is_directory && !item_ec) entry.mtime_epoch = file_mtime_epoch(item.path());
    entries->push_back(std::move(entry));
  }
  return true;
}

void remove_planned_files(const fs::path& dir,
                          const std::vector<std::string>& names,
                          int* removed, int* failed) {
  for (const auto& name : names) {
    std::error_code ec;
    const fs::path target = dir / win_encoding::path_from_utf8(name);
    if (fs::remove(target, ec)) {
      ++*removed;
      log_info("更新：downloads 目录清理，删除 " + name);
    } else if (ec) {
      ++*failed;  // 失败只记日志：清理不能阻断启动或安装
      log_warn("更新：downloads 目录清理失败（" + name + "）：" + ec.message());
    }
  }
}

}  // namespace

int keep_history_from_env() {
  constexpr int kDefault = 1;
  constexpr int kMax = 20;
  wchar_t raw[16] = {};
  const DWORD len = GetEnvironmentVariableW(L"XIAOTU_SHELL_DOWNLOAD_KEEP_HISTORY", raw,
                                            static_cast<DWORD>(sizeof(raw) / sizeof(raw[0])));
  if (len == 0 || len >= sizeof(raw) / sizeof(raw[0])) return kDefault;
  int value = _wtoi(raw);
  if (value < 0) value = 0;
  if (value > kMax) value = kMax;
  return value;
}

bool prune_download_directory(const DownloadPruneRequest& request) {
  // 目录遍历/规范化的增量操作理论上会抛（项被占用、权限变化等）。清理只是
  // 启动期兜底，任何异常都只能记日志，绝不能把壳的启动/安装一起带走。
  try {
    std::error_code ec;
    const fs::path dir = fs::absolute(request.download_dir, ec);
    if (ec) {
      log_warn("更新：downloads 目录路径解析失败，跳过清理：" + ec.message());
      return false;
    }
    if (!fs::is_directory(dir, ec) || ec) return false;  // 首次运行尚无目录

    fs::path pending_file;
    if (!resolve_direct_pending(dir, request.pending_path, &pending_file)) return false;

    std::vector<xiaotu::shell::DownloadDirEntry> entries;
    if (!collect_entries(dir, &entries)) return false;

    const std::string pending_name =
        pending_file.empty() ? std::string() : win_encoding::wide_to_utf8(pending_file.wstring());
    const auto plan = xiaotu::shell::plan_download_retention(entries, pending_name,
                                                              request.keep_history);
    int removed = 0;
    int failed = 0;
    remove_planned_files(dir, plan.remove, &removed, &failed);
    log_info("更新：downloads 目录清理完成：保留 " + std::to_string(plan.keep.size()) +
             " 项，删除 " + std::to_string(removed) + " 项" +
             (failed > 0 ? "，失败 " + std::to_string(failed) + " 项" : "") +
             "（历史包保留最近 " + std::to_string(request.keep_history) + " 个）");
    return true;
  } catch (const std::exception& e) {
    log_warn(std::string("更新：downloads 目录清理异常，已跳过：") + e.what());
    return false;
  } catch (...) {
    log_warn("更新：downloads 目录清理异常，已跳过");
    return false;
  }
}

}  // namespace xiaotu::updater
