#pragma once

#include <string>
#include <vector>

namespace xiaotu {

// 运行期容量参数。默认值与既有硬编码一致：
//   读连接 4、写锁等待 10s、导出并发 2、HTTP 工作线程 8、慢 SQL 阈值 200ms。
// 优先级：环境变量 > 默认值（非法/非正数回落默认并告警）。
struct RuntimeTuning {
  int db_read_connections = 4;
  int db_write_wait_ms = 10000;
  int export_concurrency = 2;
  int http_workers = 8;
  int slow_sql_ms = 200;
  // 延迟桶上界（毫秒，升序）；空表示用默认 10/50/100/300/1000/3000。
  std::vector<int> latency_buckets;

  std::string summary() const;
};

// XIAOTU_DB_READ_CONNECTIONS / XIAOTU_DB_WRITE_WAIT_MS /
// XIAOTU_EXPORT_CONCURRENCY / XIAOTU_HTTP_WORKERS /
// XIAOTU_SLOW_SQL_MS / XIAOTU_LATENCY_BUCKETS（如 "10,50,100,300,1000,3000"）
RuntimeTuning load_runtime_tuning();

// 单个环境变量解析，供只需要其中一项的模块复用（如导出闸门）。
int runtime_env_int(const char* name, int fallback, int minimum);

// 启动日志：打印四项生效值与固定线程池/连接池的对应关系。
void log_runtime_tuning(const RuntimeTuning& tuning);

}  // namespace xiaotu
