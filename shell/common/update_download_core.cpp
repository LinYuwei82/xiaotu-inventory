#include "update_download_core.h"

namespace xiaotu::shell {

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

}  // namespace xiaotu::shell
