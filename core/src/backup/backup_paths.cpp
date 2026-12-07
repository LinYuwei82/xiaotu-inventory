#include "backup_internal.h"

#include <chrono>
#include <cstddef>
#include <initializer_list>
#include <string_view>
#include <ctime>
#include <system_error>

#include "xiaotu/platform.h"

namespace xiaotu {
namespace backup_detail {

std::string timestamp_tag() {
  const auto now = std::chrono::system_clock::now();
  const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
  const std::tm local = local_time(seconds);
  char buffer[32] = {};
  std::strftime(buffer, sizeof(buffer), "%Y%m%d-%H%M%S", &local);
  return buffer;
}

std::filesystem::path unique_path(const std::filesystem::path& directory, std::string_view name) {
  std::filesystem::path candidate = directory / (std::string(name) + ".db");
  int suffix = 1;
  while (std::filesystem::exists(candidate)) {
    candidate = directory / (std::string(name) + "-" + std::to_string(suffix++) + ".db");
  }
  return candidate;
}

bool all_digits(std::string_view text, std::initializer_list<std::size_t> positions) {
  for (const std::size_t index : positions) {
    if (text[index] < '0' || text[index] > '9') {
      return false;
    }
  }
  return true;
}

bool parse_daily_name(const std::filesystem::path& path, std::string& stamp, std::string& month) {
  const std::string name = path.filename().string();
  if (name.rfind("app-", 0) != 0 || path.extension() != ".db") {
    return false;
  }
  const std::string core = name.substr(4, name.size() - 4 - 3);
  if (core.size() < 16 || core[8] != '-' || core[15] != '-') {
    return false;
  }
  if (!all_digits(core, {0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U, 9U, 10U, 11U, 12U, 13U, 14U})) {
    return false;
  }
  if (core.compare(16, 5, "daily") != 0) {
    return false;
  }
  // tag 后允许唯一后缀（-1、-2…），不允许其他形态。
  if (core.size() > 21 && core[21] != '-') {
    return false;
  }
  stamp = core.substr(0, 15);
  month = stamp.substr(0, 6);
  return true;
}

} // namespace backup_detail

std::filesystem::path resolve_backup_dir(const std::filesystem::path& data_dir,
                                         const std::string& configured) {
  if (configured.empty()) {
    return data_dir / "backups";
  }
  const std::filesystem::path value(configured);
  if (value.is_absolute()) {
    return value;
  }
  // 相对路径按数据目录解析，避免受启动时工作目录影响。
  return data_dir / value;
}

} // namespace xiaotu
