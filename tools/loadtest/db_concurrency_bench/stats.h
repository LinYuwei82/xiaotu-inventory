// 延迟样本、稳态窗口过滤与汇总。
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <map>
#include <mutex>
#include <numeric>
#include <string>
#include <vector>

namespace db_bench {

struct Stats {
  std::mutex mutex;
  std::map<std::string, std::vector<double>> samples;  // 毫秒
  std::map<std::string, std::vector<double>> elapsed;  // 相对开始秒数

  void add(const std::string& key, double elapsed_s, double ms) {
    std::lock_guard<std::mutex> lock(mutex);
    samples[key].push_back(ms);
    if (key == "write" || key == "read") {
      elapsed[key].push_back(elapsed_s);
    }
  }
};

struct Summary {
  std::size_t count = 0;
  double avg = 0;
  double p50 = 0;
  double p90 = 0;
  double p99 = 0;
  double max = 0;
};

inline double pick(const std::vector<double>& ordered, double ratio) {
  if (ordered.empty()) return 0.0;
  const std::size_t index = std::min<std::size_t>(
      ordered.size() - 1,
      static_cast<std::size_t>(std::llround((ordered.size() - 1) * ratio)));
  return ordered[index];
}

inline Summary summarize(std::vector<double> values) {
  Summary out;
  if (values.empty()) return out;
  std::sort(values.begin(), values.end());
  out.count = values.size();
  out.avg = std::accumulate(values.begin(), values.end(), 0.0) / values.size();
  out.p50 = pick(values, 0.50);
  out.p90 = pick(values, 0.90);
  out.p99 = pick(values, 0.99);
  out.max = values.back();
  return out;
}

// 只保留 warmup 之后的样本；若稳态窗口没有样本，退回全部样本。
inline std::vector<double> steady_values(Stats& stats, const std::string& key, double warmup) {
  std::lock_guard<std::mutex> lock(stats.mutex);
  auto it = stats.samples.find(key);
  auto eta = stats.elapsed.find(key);
  if (it == stats.samples.end()) return {};
  std::vector<double> out;
  out.reserve(it->second.size());
  if (eta == stats.elapsed.end()) {
    out = it->second;
  } else {
    for (std::size_t i = 0; i < it->second.size(); ++i) {
      if (eta->second[i] >= warmup) out.push_back(it->second[i]);
    }
    if (out.empty()) out = it->second;
  }
  return out;
}

inline std::string json_number(double value) {
  char buffer[48];
  std::snprintf(buffer, sizeof(buffer), "%.3f", value);
  return buffer;
}

}  // namespace db_bench
