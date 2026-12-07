// 人类可读阶段表与 RESULT JSON；字段和顺序保持稳定。
#pragma once

#include <cstdint>
#include <iostream>
#include <ostream>

#include "stats.h"
#include "phase.h"

namespace db_bench {

inline void print_write_summary(const PhaseResult& result, std::ostream& out) {
  out << "写入 " << result.write.count << " 笔  " << result.write_throughput << "/s  avg "
      << json_number(result.write.avg) << "ms  p50 " << json_number(result.write.p50)
      << "ms  p90 " << json_number(result.write.p90) << "ms  p99 "
      << json_number(result.write.p99) << "ms  max " << json_number(result.write.max)
      << "ms\n";
}

inline void print_read_summary(const PhaseResult& result, std::ostream& out) {
  out << "读取 " << result.read.count << " 次  " << result.read_throughput << "/s  avg "
      << json_number(result.read.avg) << "ms  p50 " << json_number(result.read.p50)
      << "ms  p99 " << json_number(result.read.p99) << "ms  max "
      << json_number(result.read.max) << "ms\n";
}

inline void print_wal_summary(const PhaseResult& result, double duration, std::ostream& out) {
  out << "WAL 峰值 " << (result.wal.peak / 1048576.0) << "MB  末值 "
      << (result.wal.final_size / 1048576.0) << "MB  回落次数 " << result.wal.drops
      << "  autocheckpoint " << result.autocheckpoint << " 页\n";
  out << "错误 " << result.errors << "  DB_BUSY " << result.busy << "  窗口 " << duration
      << "s\n";
}

inline void print_result_json(const PhaseResult& result, double duration, std::ostream& out) {
  out << "RESULT {\"writers\":" << result.writers << ",\"readers\":" << result.readers
      << ",\"duration\":" << json_number(duration)
      << ",\"write_count\":" << result.write.count
      << ",\"write_throughput\":" << json_number(result.write_throughput)
      << ",\"write_avg_ms\":" << json_number(result.write.avg)
      << ",\"write_p50_ms\":" << json_number(result.write.p50)
      << ",\"write_p90_ms\":" << json_number(result.write.p90)
      << ",\"write_p99_ms\":" << json_number(result.write.p99)
      << ",\"write_max_ms\":" << json_number(result.write.max)
      << ",\"read_count\":" << result.read.count
      << ",\"read_throughput\":" << json_number(result.read_throughput)
      << ",\"read_avg_ms\":" << json_number(result.read.avg)
      << ",\"read_p50_ms\":" << json_number(result.read.p50)
      << ",\"read_p99_ms\":" << json_number(result.read.p99)
      << ",\"read_max_ms\":" << json_number(result.read.max)
      << ",\"wal_peak_bytes\":" << result.wal.peak
      << ",\"wal_final_bytes\":" << result.wal.final_size
      << ",\"wal_drops\":" << result.wal.drops
      << ",\"wal_truncated\":" << (result.truncated ? "true" : "false")
      << ",\"errors\":" << result.errors << ",\"db_busy\":" << result.busy
      << ",\"db_bytes\":" << result.db_bytes << ",\"page_size\":" << result.page_size
      << "}\n";
}

inline void print_phase(const PhaseResult& result, double duration) {
  std::cout << "\n=== writers=" << result.writers << " readers=" << result.readers << " ===\n";
  print_write_summary(result, std::cout);
  print_read_summary(result, std::cout);
  print_wal_summary(result, duration, std::cout);
  if (result.truncated) {
    std::cout << "警告：WAL 超过 --wal-max-mb 上限，本阶段被提前截断，吞吐不可直接比较\n";
  }
  print_result_json(result, duration, std::cout);
}

}  // namespace db_bench
