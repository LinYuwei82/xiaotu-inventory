// 后台 WAL 大小采样与超限截断。
#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "common.h"

namespace db_bench {

class WalSampler {
 public:
  WalSampler(fs::path path, std::atomic<bool>& stop, std::size_t limit_bytes)
      : path_(std::move(path)), stop_(stop), limit_(limit_bytes), start_(Clock::now()) {}

  void run() {
    while (!stop_.load(std::memory_order_relaxed)) {
      sample_once();
      if (stop_.load(std::memory_order_relaxed)) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
  }

  struct Result {
    std::int64_t peak = 0;
    std::int64_t final_size = 0;
    std::int64_t drops = 0;
    bool exceeded = false;
  };

  Result result() {
    std::lock_guard<std::mutex> lock(mutex_);
    Result out;
    out.exceeded = exceeded_;
    if (samples_.empty()) return out;
    std::int64_t previous = 0;
    for (const auto& [at, size] : samples_) {
      (void)at;
      if (previous > 0 && size < previous / 2) ++out.drops;
      out.peak = std::max(out.peak, size);
      previous = size;
    }
    out.final_size = samples_.back().second;
    return out;
  }

 private:
  void sample_once() {
    std::error_code code;
    std::uintmax_t size = fs::exists(path_, code) ? fs::file_size(path_, code) : 0;
    const double at = std::chrono::duration<double>(Clock::now() - start_).count();
    std::lock_guard<std::mutex> lock(mutex_);
    samples_.emplace_back(at, static_cast<std::int64_t>(size));
    if (limit_ > 0 && size > limit_) {
      exceeded_ = true;
      stop_.store(true, std::memory_order_relaxed);
    }
  }

  fs::path path_;
  std::atomic<bool>& stop_;
  std::size_t limit_;
  Clock::time_point start_;
  std::mutex mutex_;
  std::vector<std::pair<double, std::int64_t>> samples_;
  bool exceeded_ = false;
};

}  // namespace db_bench
