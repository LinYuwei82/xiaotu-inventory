#pragma once

// 进程内请求指标：固定延迟桶 + 路径计数，仅用于 /api/metrics 现场排查。
// 不引第三方依赖、不落盘、不做精确分位；bucket 足够回答「是慢在少数请求还是整体」。

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace xiaotu {

class RequestMetrics {
 public:
  static RequestMetrics& instance();

  // 记录一次已完成的请求；elapsed_ms 为路由处理器耗时（不含网络读写）。
  void record(const std::string& path, int status, double elapsed_ms);

  struct LatencyBuckets {
    std::uint64_t lt_10 = 0;
    std::uint64_t lt_50 = 0;
    std::uint64_t lt_100 = 0;
    std::uint64_t lt_300 = 0;
    std::uint64_t lt_1000 = 0;
    std::uint64_t lt_3000 = 0;
    std::uint64_t ge_3000 = 0;
  };

  struct Snapshot {
    std::uint64_t total = 0;
    std::uint64_t client_errors = 0;  // 4xx
    std::uint64_t server_errors = 0;  // 5xx
    double total_ms = 0.0;
    double max_ms = 0.0;
    LatencyBuckets latency;
    std::vector<std::pair<std::string, std::uint64_t>> top_paths;  // 计数前 10
  };

  Snapshot snapshot() const;

 private:
  RequestMetrics() = default;

  mutable std::mutex mutex_;
  Snapshot data_;
  std::map<std::string, std::uint64_t> paths_;
};

}  // namespace xiaotu
