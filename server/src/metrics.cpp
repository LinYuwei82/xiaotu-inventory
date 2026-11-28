#include "xiaotu/metrics.h"

#include <algorithm>

namespace xiaotu {

RequestMetrics& RequestMetrics::instance() {
  static RequestMetrics metrics;
  return metrics;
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
  if (elapsed_ms < 10) {
    ++data_.latency.lt_10;
  } else if (elapsed_ms < 50) {
    ++data_.latency.lt_50;
  } else if (elapsed_ms < 100) {
    ++data_.latency.lt_100;
  } else if (elapsed_ms < 300) {
    ++data_.latency.lt_300;
  } else if (elapsed_ms < 1000) {
    ++data_.latency.lt_1000;
  } else if (elapsed_ms < 3000) {
    ++data_.latency.lt_3000;
  } else {
    ++data_.latency.ge_3000;
  }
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
