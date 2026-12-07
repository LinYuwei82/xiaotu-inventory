// 隔离磁盘同步成本：同一条极简写事务，分别走 write（NORMAL）与 write_durable（FULL）。
#pragma once

#include <chrono>
#include <cstdint>
#include <ostream>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/migrations.h"

#include "common.h"
#include "stats.h"

namespace db_bench {

inline Summary measure_probe(xiaotu::Db& db, bool durable, int iterations) {
  std::vector<double> samples;
  samples.reserve(iterations);
  for (int i = 0; i < iterations; ++i) {
    const auto began = Clock::now();
    auto body = [&](xiaotu::Conn& conn) {
      xiaotu::Stmt stmt(conn, "INSERT INTO probe(x) VALUES (?);");
      stmt.bind(1, static_cast<std::int64_t>(i)).run();
    };
    if (durable) {
      db.write_durable(body);
    } else {
      db.write(body);
    }
    samples.push_back(
        std::chrono::duration<double, std::milli>(Clock::now() - began).count());
  }
  return summarize(samples);
}

inline void print_probe(const Summary& normal, const Summary& durable, std::ostream& out) {
  out << "同步探针（单条 INSERT 事务）: NORMAL p50 " << json_number(normal.p50) << "ms  p99 "
      << json_number(normal.p99) << "ms | FULL(durable) p50 " << json_number(durable.p50)
      << "ms  p99 " << json_number(durable.p99) << "ms\n";
  out << "DURABILITY_PROBE {\"normal_p50_ms\":" << json_number(normal.p50)
      << ",\"normal_p99_ms\":" << json_number(normal.p99)
      << ",\"durable_p50_ms\":" << json_number(durable.p50)
      << ",\"durable_p99_ms\":" << json_number(durable.p99) << "}\n";
}

inline void durability_probe(const fs::path& path, std::ostream& out) {
  xiaotu::Db db(path, 1, std::chrono::seconds(10));
  xiaotu::migrate(db);
  db.write_raw([&](xiaotu::Conn& conn) {
    xiaotu::exec_sql(conn, "CREATE TABLE IF NOT EXISTS probe(x INTEGER);");
  });
  const Summary normal = measure_probe(db, false, 300);
  const Summary durable = measure_probe(db, true, 300);
  print_probe(normal, durable, out);
}

}  // namespace db_bench
