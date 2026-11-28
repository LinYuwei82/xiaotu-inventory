#include "xiaotu/runtime_tuning.h"

#include <cerrno>
#include <climits>
#include <cstdlib>
#include <string>
#include <vector>

#include "xiaotu/log.h"

namespace xiaotu {
namespace {

// 逗号分隔的正整数列表；非法项跳过，全部非法时返回空（调用方回落默认）。
std::vector<int> runtime_env_int_list(const char* name) {
  std::vector<int> values;
  const char* raw = std::getenv(name);
  if (raw == nullptr || *raw == '\0') return values;
  std::string text(raw);
  std::size_t start = 0;
  while (start <= text.size()) {
    const std::size_t comma = text.find(',', start);
    const std::string part =
        text.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
    if (!part.empty()) {
      errno = 0;
      char* end = nullptr;
      const long value = std::strtol(part.c_str(), &end, 10);
      if (errno == 0 && end != part.c_str() && *end == '\0' && value > 0 && value <= INT_MAX) {
        values.push_back(static_cast<int>(value));
      }
    }
    if (comma == std::string::npos) break;
    start = comma + 1;
  }
  if (values.empty()) {
    log_warn(std::string("环境变量 ") + name + "=" + raw + " 无有效正整数，使用默认值");
  }
  return values;
}

}  // namespace
int runtime_env_int(const char* name, int fallback, int minimum) {
  const char* raw = std::getenv(name);
  if (raw == nullptr || *raw == '\0') return fallback;
  errno = 0;
  char* end = nullptr;
  const long value = std::strtol(raw, &end, 10);
  if (errno != 0 || end == raw || *end != '\0' || value < minimum || value > INT_MAX) {
    log_warn(std::string("环境变量 ") + name + "=" + raw + " 无效（应为 >= " +
             std::to_string(minimum) + " 的整数），使用默认值 " + std::to_string(fallback));
    return fallback;
  }
  return static_cast<int>(value);
}

RuntimeTuning load_runtime_tuning() {
  RuntimeTuning tuning;
  tuning.db_read_connections = runtime_env_int("XIAOTU_DB_READ_CONNECTIONS", 4, 1);
  tuning.db_write_wait_ms = runtime_env_int("XIAOTU_DB_WRITE_WAIT_MS", 10000, 1);
  tuning.export_concurrency = runtime_env_int("XIAOTU_EXPORT_CONCURRENCY", 2, 1);
  tuning.http_workers = runtime_env_int("XIAOTU_HTTP_WORKERS", 8, 1);
  tuning.slow_sql_ms = runtime_env_int("XIAOTU_SLOW_SQL_MS", 200, 1);
  tuning.latency_buckets = runtime_env_int_list("XIAOTU_LATENCY_BUCKETS");
  return tuning;
}

std::string RuntimeTuning::summary() const {
  std::string buckets;
  if (latency_buckets.empty()) {
    buckets = "10/50/100/300/1000/3000";
  } else {
    for (std::size_t i = 0; i < latency_buckets.size(); ++i) {
      if (i != 0) buckets += "/";
      buckets += std::to_string(latency_buckets[i]);
    }
  }
  return "读连接=" + std::to_string(db_read_connections) +
         " 写等待=" + std::to_string(db_write_wait_ms) + "ms" +
         " 导出并发=" + std::to_string(export_concurrency) +
         " HTTP工作线程=" + std::to_string(http_workers) +
         " 慢SQL阈值=" + std::to_string(slow_sql_ms) + "ms" +
         " 延迟桶=" + buckets;
}

void log_runtime_tuning(const RuntimeTuning& tuning) {
  log_info("运行参数 " + tuning.summary() +
           "（可用 XIAOTU_DB_READ_CONNECTIONS / XIAOTU_DB_WRITE_WAIT_MS / "
           "XIAOTU_EXPORT_CONCURRENCY / XIAOTU_HTTP_WORKERS / XIAOTU_SLOW_SQL_MS / "
           "XIAOTU_LATENCY_BUCKETS 覆盖）");
}

}  // namespace xiaotu
