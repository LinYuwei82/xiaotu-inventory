#include "update_download_core.h"

#include <algorithm>
#include <unordered_map>
#include <utility>

namespace xiaotu::shell {
namespace {

// 命名匹配全部按 ASCII 大小写不敏感：Windows 文件系统本身不区分大小写，
// pending_path 与目录项的大小写可能不一致。
char ascii_lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

std::string lower_ascii(std::string_view s) {
  std::string out(s);
  for (char& c : out) c = ascii_lower(c);
  return out;
}

bool ends_with_ci(std::string_view s, std::string_view suffix) {
  if (s.size() < suffix.size()) return false;
  const std::size_t offset = s.size() - suffix.size();
  for (std::size_t i = 0; i < suffix.size(); ++i) {
    if (ascii_lower(s[offset + i]) != ascii_lower(suffix[i])) return false;
  }
  return true;
}

bool starts_with_ci(std::string_view s, std::string_view prefix) {
  if (s.size() < prefix.size()) return false;
  for (std::size_t i = 0; i < prefix.size(); ++i) {
    if (ascii_lower(s[i]) != ascii_lower(prefix[i])) return false;
  }
  return true;
}

constexpr std::string_view kPartSuffix = ".part";

// 文件名（小写）→ 原始名；只统计非目录项，供 .part 判断 dest 是否存在。
std::unordered_map<std::string, std::string> collect_files(
    const std::vector<DownloadDirEntry>& entries) {
  std::unordered_map<std::string, std::string> files;
  for (const auto& entry : entries) {
    if (!entry.is_directory) files[lower_ascii(entry.name)] = entry.name;
  }
  return files;
}

// pending 的 dest 与同名 .part 无条件保留（可能正在下载）。
bool is_pending_entry(const std::string& lower, const std::string& pending_lower,
                      const std::string& pending_part_lower) {
  return (!pending_lower.empty() && lower == pending_lower) ||
         (!pending_part_lower.empty() && lower == pending_part_lower);
}

void scan_download_entries(const std::vector<DownloadDirEntry>& entries,
                           const std::unordered_map<std::string, std::string>& files,
                           const std::string& pending_lower,
                           const std::string& pending_part_lower,
                           std::vector<const DownloadDirEntry*>& history,
                           std::vector<std::string>& orphan_parts, RetentionPlan& plan) {
  for (const auto& entry : entries) {
    if (entry.is_directory) continue;  // 目录一律不碰
    const std::string lower = lower_ascii(entry.name);
    if (is_pending_entry(lower, pending_lower, pending_part_lower)) {
      plan.keep.push_back(entry.name);
      continue;
    }
    if (!ends_with_ci(entry.name, kPartSuffix)) {
      if (is_recognized_install_package(entry.name)) history.push_back(&entry);
      // 其余（目录/无法识别文件/非安装包）一律跳过。
      continue;
    }
    const std::string base_lower = lower.substr(0, lower.size() - kPartSuffix.size());
    if (!is_recognized_install_package(base_lower)) continue;  // 无法识别的 .part 跳过
    // dest 仍存在 → 可能是未完成下载但宿主还在，不动；dest 消失才是孤儿。
    if (files.find(base_lower) == files.end()) orphan_parts.push_back(entry.name);
  }
}

// 历史包按 mtime 从新到旧；同 mtime 用文件名兜底，保证结果稳定。
bool newer_entry_first(const DownloadDirEntry* a, const DownloadDirEntry* b) {
  if (a->mtime_epoch != b->mtime_epoch) return a->mtime_epoch > b->mtime_epoch;
  return lower_ascii(a->name) < lower_ascii(b->name);
}

void select_history(const std::vector<const DownloadDirEntry*>& history, int keep_count,
                    const std::unordered_map<std::string, std::string>& files,
                    const std::string& pending_part_lower, RetentionPlan& plan) {
  for (std::size_t i = 0; i < history.size(); ++i) {
    if (static_cast<int>(i) < keep_count) {
      plan.keep.push_back(history[i]->name);
      continue;
    }
    plan.remove.push_back(history[i]->name);
    // 被删历史包的 .part 一并删除（截断/中断留下的半截包，没有保留价值）。
    const auto part_it = files.find(lower_ascii(history[i]->name) + std::string(kPartSuffix));
    if (part_it != files.end() && lower_ascii(part_it->second) != pending_part_lower) {
      plan.remove.push_back(part_it->second);
    }
  }
}

void dedupe_names(std::vector<std::string>& names) {
  std::sort(names.begin(), names.end());
  names.erase(std::unique(names.begin(), names.end()), names.end());
}

}  // namespace

const char* download_phase_name(DownloadPhase phase) {
  switch (phase) {
    case DownloadPhase::kIdle:
      return "IDLE";
    case DownloadPhase::kRunning:
      return "DOWNLOADING";
    case DownloadPhase::kDone:
      return "DONE";
    case DownloadPhase::kFailed:
      return "FAILED";
    case DownloadPhase::kCanceled:
      return "CANCELED";
  }
  return "IDLE";
}

bool download_phase_from_name(std::string_view name, DownloadPhase& out) {
  if (name == "IDLE") out = DownloadPhase::kIdle;
  else if (name == "DOWNLOADING") out = DownloadPhase::kRunning;
  else if (name == "DONE") out = DownloadPhase::kDone;
  else if (name == "FAILED") out = DownloadPhase::kFailed;
  else if (name == "CANCELED") out = DownloadPhase::kCanceled;
  else return false;
  return true;
}

bool download_reusable(bool file_exists, std::int64_t actual_size, std::int64_t expect_size,
                       const std::string& actual_sha256, const std::string& expect_sha256) {
  if (!file_exists) return false;
  const auto iequal = [](std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
      const char ca = a[i] >= 'A' && a[i] <= 'Z' ? static_cast<char>(a[i] - 'A' + 'a') : a[i];
      const char cb = b[i] >= 'A' && b[i] <= 'Z' ? static_cast<char>(b[i] - 'A' + 'a') : b[i];
      if (ca != cb) return false;
    }
    return true;
  };
  // 与引擎规则 2 同口径：声明的每项都必须匹配（大小不一致直接拒绝，
  // 即使 sha 碰巧一致也说明清单与本机状态有出入）。
  if (expect_size > 0 && actual_size != expect_size) return false;
  if (!expect_sha256.empty()) {
    return !actual_sha256.empty() && iequal(actual_sha256, expect_sha256);
  }
  return expect_size > 0 || !actual_sha256.empty();  // 至少有一项可核对
}

bool download_done_state_valid(bool file_exists, std::int64_t actual_size,
                               const std::string& actual_sha256,
                               std::int64_t recorded_size,
                               const std::string& recorded_sha256) {
  // 与复用判定同口径：记录的大小 / sha 是唯一可信基准；两项都没记录时
  // 无法证明包完好，按不可信处理（宁可重下，也不把损坏包交给安装）。
  return download_reusable(file_exists, actual_size, recorded_size, actual_sha256,
                           recorded_sha256);
}

bool should_persist_progress(std::int64_t now_epoch, std::int64_t last_persist_epoch) {
  return now_epoch != last_persist_epoch;
}

std::string basename_from_url(const std::string& url) {
  const auto frag = url.find_first_of("?#");
  const std::string_view path = frag == std::string::npos ? std::string_view(url)
                                                          : std::string_view(url).substr(0, frag);
  const auto slash = path.find_last_of('/');
  std::string name = slash == std::string_view::npos ? std::string(path)
                                                     : std::string(path.substr(slash + 1));
  if (name.empty()) name = "update.pkg";
  return name;
}

bool is_recognized_install_package(std::string_view name) {
  // 前缀限定 xiaotu-，避免把用户/其它进程放进来的同名后缀文件当安装包处理。
  if (!starts_with_ci(name, "xiaotu-")) return false;
  if (ends_with_ci(name, "-win64-setup.exe")) return true;
  if (ends_with_ci(name, "-win64-portable.zip")) return true;
  if (ends_with_ci(name, "-win64-tree.zip")) return true;
  if (ends_with_ci(name, "-win64.zip")) return true;  // 旧绿色包命名
  // 壳单文件产物：xiaotu-shell-<ver>-win64.exe（不能只按 .exe 后缀放宽，
  // 否则任意 xiaotu-*.exe 都会被当成可删安装包）。
  return starts_with_ci(name, "xiaotu-shell-") && ends_with_ci(name, "-win64.exe");
}

RetentionPlan plan_download_retention(const std::vector<DownloadDirEntry>& entries,
                                      const std::string& pending_name, int keep_history) {
  RetentionPlan plan;
  const int keep_count = keep_history < 0 ? 0 : keep_history;
  const std::string pending_lower = lower_ascii(pending_name);
  const std::string pending_part_lower =
      pending_lower.empty() ? std::string() : pending_lower + std::string(kPartSuffix);

  const std::unordered_map<std::string, std::string> files = collect_files(entries);
  std::vector<const DownloadDirEntry*> history;
  std::vector<std::string> orphan_parts;
  scan_download_entries(entries, files, pending_lower, pending_part_lower, history, orphan_parts,
                        plan);

  std::sort(history.begin(), history.end(), newer_entry_first);
  select_history(history, keep_count, files, pending_part_lower, plan);
  for (auto& name : orphan_parts) plan.remove.push_back(std::move(name));

  // 去重并排序，便于日志与测试断言稳定。
  dedupe_names(plan.remove);
  dedupe_names(plan.keep);
  return plan;
}

}  // namespace xiaotu::shell
