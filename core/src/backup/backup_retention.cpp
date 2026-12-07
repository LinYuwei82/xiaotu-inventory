#include "backup_internal.h"

#include <algorithm>
#include <map>
#include <set>
#include <system_error>
#include <vector>

#include "xiaotu/log.h"
#include "xiaotu/platform.h"

namespace xiaotu {
namespace {

struct DailyEntry {
  std::filesystem::path path;
  std::string stamp;
  std::string month;
};

std::vector<DailyEntry> collect_daily_entries(const std::filesystem::path& directory,
                                              std::error_code& error) {
  std::vector<DailyEntry> entries;
  for (const auto& item : std::filesystem::directory_iterator(directory, error)) {
    if (error) {
      break;
    }
    if (!item.is_regular_file(error)) {
      continue;
    }
    std::string stamp;
    std::string month;
    if (backup_detail::parse_daily_name(item.path(), stamp, month)) {
      entries.push_back(DailyEntry{.path = item.path(), .stamp = stamp, .month = month});
    }
  }
  return entries;
}

std::set<std::filesystem::path> select_retention(const std::vector<DailyEntry>& entries,
                                                 int daily_keep) {
  std::set<std::filesystem::path> keep;
  const std::size_t daily =
      std::min<std::size_t>(entries.size(), static_cast<std::size_t>(std::max(daily_keep, 0)));
  for (std::size_t i = 0; i < daily; ++i) {
    keep.insert(entries[i].path);
  }
  std::map<std::string, int> monthly_seen;
  for (const auto& entry : entries) {
    if (monthly_seen[entry.month] >= kMonthlyBackupKeep) {
      continue;
    }
    ++monthly_seen[entry.month];
    keep.insert(entry.path);
  }
  return keep;
}

} // namespace

RetentionResult apply_daily_retention(const std::filesystem::path& directory, int daily_keep) {
  RetentionResult result;
  std::error_code error;
  if (!std::filesystem::is_directory(directory, error)) {
    return result;
  }
  auto entries = collect_daily_entries(directory, error);
  std::sort(entries.begin(), entries.end(), [](const DailyEntry& left, const DailyEntry& right) {
    return left.stamp > right.stamp;
  });
  const auto keep = select_retention(entries, daily_keep);

  for (const auto& entry : entries) {
    if (keep.count(entry.path) != 0) {
      ++result.kept;
      continue;
    }
    std::filesystem::remove(entry.path, error);
    if (error) {
      log_warn("清理旧备份失败：" + path_to_utf8(entry.path) + "：" + error.message());
      error.clear();
      continue;
    }
    ++result.removed;
  }
  return result;
}

} // namespace xiaotu
