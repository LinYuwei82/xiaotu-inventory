#pragma once

// 进程内请求指标：可配置延迟桶 + 路径计数，仅用于 /api/metrics 现场排查。
// 不引第三方依赖、不落盘、不做精确分位；bucket 足够回答「是慢在少数请求还是整体」。

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace xiaotu {

class RequestMetrics {
 public:
  // 上界数量；另有一个「>= 最后一个上界」的溢出桶。
  static constexpr std::size_t kBoundCount = 6;

  static RequestMetrics& instance();

  // 记录一次已完成的请求；elapsed_ms 为路由处理器耗时（不含网络读写）。
  void record(const std::string& path, int status, double elapsed_ms);

  // 配置延迟桶上界（毫秒，升序，最多 kBoundCount 个；0 与非法值忽略）。
  // 未配置时使用默认 10/50/100/300/1000/3000。启动时调用一次。
  void configure_latency_bounds(const std::vector<std::uint64_t>& bounds_ms);

  struct Snapshot {
    std::uint64_t total = 0;
    std::uint64_t client_errors = 0;  // 4xx
    std::uint64_t server_errors = 0;  // 5xx
    double total_ms = 0.0;
    double max_ms = 0.0;
    // bounds_ms 升序；0 表示该槽位未配置。buckets[i] 统计 < bounds_ms[i]，
    // buckets[kBoundCount] 统计 >= 最后一个有效上界。
    std::array<std::uint64_t, kBoundCount> bounds_ms{10, 50, 100, 300, 1000, 3000};
    std::array<std::uint64_t, kBoundCount + 1> buckets{};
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
