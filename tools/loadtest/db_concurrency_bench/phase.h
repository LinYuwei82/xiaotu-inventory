// 单个读写阶段的执行、计数与数据库元数据采集。
#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "xiaotu/db.h"

#include "common.h"
#include "options.h"
#include "stats.h"
#include "wal_sampler.h"
#include "workers.h"

namespace db_bench {

struct PhaseResult {
  int writers = 0;
  int readers = 0;
  Summary write;
  Summary read;
  double write_throughput = 0;
  double read_throughput = 0;
  std::int64_t writes = 0;
  std::int64_t reads = 0;
  std::int64_t errors = 0;
  std::int64_t busy = 0;
  WalSampler::Result wal;
  std::int64_t db_bytes = 0;
  int page_size = 0;
  int autocheckpoint = 0;
  bool truncated = false;
};

struct PhaseCounters {
  std::atomic<std::int64_t> writes{0};
  std::atomic<std::int64_t> reads{0};
  std::atomic<std::int64_t> errors{0};
  std::atomic<std::int64_t> busy{0};
  std::atomic<bool> stop{false};
};

inline std::vector<std::int64_t> make_item_ids(const Options& options) {
  std::vector<std::int64_t> item_ids;
  item_ids.reserve(options.items);
  for (int index = 0; index < options.items; ++index) {
    item_ids.push_back(kItemIdBase + index);
  }
  return item_ids;
}

inline fs::path prepare_phase_db(int writers, int readers, const fs::path& template_path,
                                 const fs::path& work_dir) {
  const fs::path db_path =
      work_dir / ("bench-w" + std::to_string(writers) + "-r" + std::to_string(readers) + ".db");
  std::error_code code;
  fs::remove(db_path, code);
  fs::remove(fs::path(db_path.string() + "-wal"), code);
  fs::remove(fs::path(db_path.string() + "-shm"), code);
  fs::copy_file(template_path, db_path, fs::copy_options::overwrite_existing);
  return db_path;
}

inline void run_workers(xiaotu::Db& db, const Options& options,
                        const std::vector<std::int64_t>& item_ids, Stats& stats,
                        PhaseCounters& counters, Clock::time_point start,
                        Clock::time_point deadline, int writers, int readers) {
  std::vector<std::thread> threads;
  for (int index = 0; index < writers; ++index) {
    threads.emplace_back([&, index] {
      writer_loop(db, options, item_ids, stats, start, deadline, counters.writes,
                  counters.errors, counters.busy, counters.stop, index);
    });
  }
  for (int index = 0; index < readers; ++index) {
    threads.emplace_back([&, index] {
      reader_loop(db, options, stats, start, deadline, counters.reads, counters.errors,
                  counters.stop, index);
    });
  }
  for (auto& thread : threads) thread.join();
}

inline void summarize_phase(PhaseResult& result, Stats& stats, const Options& options) {
  const double window = std::max(0.001, options.duration);
  result.write = summarize(steady_values(stats, "write", options.warmup));
  result.read = summarize(steady_values(stats, "read", options.warmup));
  result.write_throughput = static_cast<double>(result.write.count) / window;
  result.read_throughput = static_cast<double>(result.read.count) / window;
}

inline void read_db_metadata(xiaotu::Db& db, PhaseResult& result, const fs::path& db_path) {
  db.read([&](xiaotu::Conn& conn) {
    xiaotu::Stmt page(conn, "PRAGMA page_size;");
    if (page.step()) result.page_size = static_cast<int>(page.i64(0));
    xiaotu::Stmt auto_ckpt(conn, "PRAGMA wal_autocheckpoint;");
    if (auto_ckpt.step()) result.autocheckpoint = static_cast<int>(auto_ckpt.i64(0));
  });
  std::error_code code;
  if (fs::exists(db_path, code)) {
    result.db_bytes = static_cast<std::int64_t>(fs::file_size(db_path, code));
  }
}

inline PhaseResult run_phase(const Options& options, int writers, int readers,
                             const fs::path& template_path, const fs::path& work_dir) {
  const fs::path db_path = prepare_phase_db(writers, readers, template_path, work_dir);
  xiaotu::Db db(db_path, 4, std::chrono::seconds(10));
  Stats stats;
  PhaseCounters counters;
  const auto item_ids = make_item_ids(options);
  WalSampler wal(fs::path(db_path.string() + "-wal"), counters.stop,
                 static_cast<std::size_t>(options.wal_max_mb * 1024 * 1024));
  std::thread wal_thread([&] { wal.run(); });
  const auto start = Clock::now();
  const auto deadline = start + std::chrono::duration_cast<Clock::duration>(
                                    std::chrono::duration<double>(options.warmup + options.duration));
  run_workers(db, options, item_ids, stats, counters, start, deadline, writers, readers);
  counters.stop.store(true, std::memory_order_relaxed);
  wal_thread.join();

  PhaseResult result;
  result.writers = writers;
  result.readers = readers;
  result.wal = wal.result();
  result.writes = counters.writes.load();
  result.reads = counters.reads.load();
  result.errors = counters.errors.load();
  result.busy = counters.busy.load();
  result.truncated = result.wal.exceeded;
  summarize_phase(result, stats, options);
  read_db_metadata(db, result, db_path);
  return result;
}

}  // namespace db_bench
