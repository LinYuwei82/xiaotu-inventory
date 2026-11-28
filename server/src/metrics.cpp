#include "xiaotu/metrics.h"

#include <algorithm>

namespace xiaotu {

RequestMetrics& RequestMetrics::instance() {
  static RequestMetrics metrics;
  return metrics;
}

void RequestMetrics::configure_latency_bounds(const std::vector<std::uint64_t>& bounds_ms) {
  std::vector<std::uint64_t> cleaned;
  for (const std::uint64_t bound : bounds_ms) {
    if (bound > 0) cleaned.push_back(bound);
  }
  if (cleaned.empty()) return;
  std::sort(cleaned.begin(), cleaned.end());
  cleaned.erase(std::unique(cleaned.begin(), cleaned.end()), cleaned.end());
  if (cleaned.size() > kBoundCount) cleaned.resize(kBoundCount);

  std::lock_guard<std::mutex> lock(mutex_);
  data_.bounds_ms = {};
  data_.buckets = {};
  for (std::size_t i = 0; i < cleaned.size(); ++i) {
    data_.bounds_ms[i] = cleaned[i];
  }
}

void RequestMetrics::record(const std::string& path, int status, double elapsed_ms) {
  std::lock_guard<std::mutex> lock(mutex_);
  ++data_.total;
  if (status >= 500) {
    ++data_.server_errors;
  } else if (status >= 400) {
    ++data_.client_errors;
  }
  data_.total_ms += elapsed_ms;
  data_.max_ms = std::max(data_.max_ms, elapsed_ms);
  // 找到第一个大于耗时的上界；都不满足则落到溢出桶。
  std::size_t slot = kBoundCount;
  for (std::size_t i = 0; i < kBoundCount; ++i) {
    if (data_.bounds_ms[i] != 0 && elapsed_ms < static_cast<double>(data_.bounds_ms[i])) {
      slot = i;
      break;
    }
  }
  ++data_.buckets[slot];
  ++paths_[path];
}

RequestMetrics::Snapshot RequestMetrics::snapshot() const {
  std::lock_guard<std::mutex> lock(mutex_);
  Snapshot copy = data_;
  std::vector<std::pair<std::string, std::uint64_t>> ranked(paths_.begin(), paths_.end());
  std::sort(ranked.begin(), ranked.end(), [](const auto& left, const auto& right) {
    return left.second > right.second;
  });
  if (ranked.size() > 10) {
    ranked.resize(10);
  }
  copy.top_paths = std::move(ranked);
  return copy;
}

}  // namespace xiaotu
