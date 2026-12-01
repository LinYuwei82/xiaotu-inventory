// 数据库并发结构压测器（真实引擎版）。
//
// 直接链接仓库的 xiaotu_core，用真实 Db / DocumentEngine / StockService 跑：
//   - 写：DocumentEngine::save_and_approve("SAL_OUT")，即「保存并审核的销售出库单」，
//         走 Db::write_durable（BEGIN IMMEDIATE + synchronous=FULL 提交）；
//   - 读：StockService::balances / StockService::ledger / DocumentEngine::list_page，
//         走 Db::read（4 条只读连接池）。
// 不改连接结构、不改业务代码，只做参数化的并发与时长。
//
// 用法见 tools/loadtest/run_db_concurrency_bench.sh。单阶段输出人类可读表，
// 另输出一行 "RESULT {json}" 便于脚本汇总。

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

#include "xiaotu/db.h"
#include "xiaotu/document.h"
#include "xiaotu/error.h"
#include "xiaotu/ids.h"
#include "xiaotu/migrations.h"
#include "xiaotu/stock_service.h"

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {

constexpr int kDefaultWarehouse = 1;
constexpr std::int64_t kCustomerArchiveId = 7001;
constexpr std::int64_t kCustomerPartnerId = 9001;
constexpr std::int64_t kSupplierArchiveId = 8001;
constexpr std::int64_t kSupplierPartnerId = 9002;
constexpr std::int64_t kItemIdBase = 500000;
constexpr std::int64_t kLineQty = 12500;          // 1.25 个单位（×10000）
constexpr std::int64_t kLinePriceCents = 150;     // 1.50 元
constexpr std::int64_t kSeedBalanceQty = 1000000000000LL;
constexpr std::int64_t kSeedBalanceAmount = 15000000000LL;

struct Options {
  int writers = 4;
  int readers = 4;
  double duration = 20.0;
  double warmup = 3.0;
  int lines = 3;
  int items = 32;
  int seed_docs = 0;
  double read_think_ms = 5.0;
  double wal_max_mb = 1024.0;
  std::vector<std::pair<int, int>> phases;
  std::string db_dir;
  bool keep_db = false;
};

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

double pick(const std::vector<double>& ordered, double ratio) {
  if (ordered.empty()) return 0.0;
  const std::size_t index = std::min<std::size_t>(
      ordered.size() - 1,
      static_cast<std::size_t>(std::llround((ordered.size() - 1) * ratio)));
  return ordered[index];
}

Summary summarize(std::vector<double> values) {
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
std::vector<double> steady_values(Stats& stats, const std::string& key, double warmup) {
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

std::string json_number(double value) {
  char buffer[48];
  std::snprintf(buffer, sizeof(buffer), "%.3f", value);
  return buffer;
}

std::int64_t next_id() { return xiaotu::next_id(); }

void seed_database(xiaotu::Db& db, const Options& options) {
  const std::string stamp = xiaotu::now_text();
  const std::string today = xiaotu::today_text();
  db.write_raw([&](xiaotu::Conn& conn) {
    xiaotu::exec_sql(conn, "BEGIN IMMEDIATE;");
    try {
      for (int index = 0; index < options.items; ++index) {
        const std::int64_t item_id = kItemIdBase + index;
        {
          xiaotu::Stmt stmt(conn,
                            "INSERT INTO item (id, code, name, spec, unit, status, is_deleted,"
                            " created_at, created_by, updated_at, updated_by, unit_id,"
                            " category_id, tax_rate_bp, barcode) VALUES (?, ?, ?, '', '千克',"
                            " 1, 0, ?, 'bench', ?, 'bench', 7, 0, 0, '');");
          stmt.bind(1, item_id)
              .bind(2, "BENCH-" + std::to_string(index))
              .bind(3, "压测商品 " + std::to_string(index))
              .bind(4, stamp)
              .bind(5, stamp)
              .run();
        }
        {
          xiaotu::Stmt stmt(conn,
                            "INSERT INTO stock_balance (warehouse_id, item_id, qty,"
                            " amount_cents, updated_at) VALUES (?, ?, ?, ?, ?);");
          stmt.bind(1, static_cast<std::int64_t>(kDefaultWarehouse))
              .bind(2, item_id)
              .bind(3, kSeedBalanceQty)
              .bind(4, kSeedBalanceAmount)
              .bind(5, stamp)
              .run();
        }
      }
      {
        xiaotu::Stmt stmt(conn,
                          "INSERT INTO customer (id, code, name, contact, phone, address,"
                          " status, is_deleted, created_at, created_by, updated_at,"
                          " updated_by, tax_no, credit_limit_cents)"
                          " VALUES (?, 'BENCH-CUS', '压测客户', '', '', '', 1, 0, ?, 'bench',"
                          " ?, 'bench', '', 0);");
        stmt.bind(1, kCustomerArchiveId).bind(2, stamp).bind(3, stamp).run();
      }
      {
        xiaotu::Stmt stmt(conn,
                          "INSERT INTO partner (id, code, name, contact, phone, address,"
                          " tax_no, is_customer, is_supplier, credit_limit_cents, credit_days,"
                          " merged_into, status, is_deleted, created_at, created_by,"
                          " updated_at, updated_by, origin)"
                          " VALUES (?, 'BENCH-CUS', '压测客户', '', '', '', '', 1, 0, 0, 0, 0,"
                          " 1, 0, ?, 'bench', ?, 'bench', 'MANUAL');");
        stmt.bind(1, kCustomerPartnerId).bind(2, stamp).bind(3, stamp).run();
      }
      {
        xiaotu::Stmt stmt(conn,
                          "INSERT INTO partner_legacy_map (side, legacy_id, partner_id,"
                          " legacy_code, partner_code, created_at)"
                          " VALUES ('customer', ?, ?, 'BENCH-CUS', 'BENCH-CUS', ?);");
        stmt.bind(1, kCustomerArchiveId).bind(2, kCustomerPartnerId).bind(3, stamp).run();
      }
      {
        xiaotu::Stmt stmt(conn,
                          "INSERT INTO supplier (id, code, name, contact, phone, address,"
                          " status, is_deleted, created_at, created_by, updated_at,"
                          " updated_by, tax_no)"
                          " VALUES (?, 'BENCH-SUP', '压测供应商', '', '', '', 1, 0, ?, 'bench',"
                          " ?, 'bench', '');");
        stmt.bind(1, kSupplierArchiveId).bind(2, stamp).bind(3, stamp).run();
      }
      {
        xiaotu::Stmt stmt(conn,
                          "INSERT INTO partner (id, code, name, contact, phone, address,"
                          " tax_no, is_customer, is_supplier, credit_limit_cents, credit_days,"
                          " merged_into, status, is_deleted, created_at, created_by,"
                          " updated_at, updated_by, origin)"
                          " VALUES (?, 'BENCH-SUP', '压测供应商', '', '', '', '', 0, 1, 0, 0, 0,"
                          " 1, 0, ?, 'bench', ?, 'bench', 'MANUAL');");
        stmt.bind(1, kSupplierPartnerId).bind(2, stamp).bind(3, stamp).run();
      }

      if (options.seed_docs > 0) {
        for (int index = 0; index < options.seed_docs; ++index) {
          char doc_no[32];
          std::snprintf(doc_no, sizeof(doc_no), "SEED%08d", index);
          xiaotu::Stmt stmt(conn,
                            "INSERT INTO doc_header (id, doc_no, doc_type, doc_date,"
                            " warehouse_id, customer, status, total_qty, total_amount_cents,"
                            " created_at, approved_at, partner_id, customer_id)"
                            " VALUES (?, ?, 'SAL_OUT', ?, ?, '压测客户', 'APPROVED', ?, ?, ?,"
                            " ?, ?, ?);");
          stmt.bind(1, next_id())
              .bind(2, doc_no)
              .bind(3, today)
              .bind(4, static_cast<std::int64_t>(kDefaultWarehouse))
              .bind(5, kLineQty)
              .bind(6, kLinePriceCents)
              .bind(7, stamp)
              .bind(8, stamp)
              .bind(9, kCustomerPartnerId)
              .bind(10, kCustomerArchiveId)
              .run();
        }
      }
      xiaotu::exec_sql(conn, "COMMIT;");
    } catch (...) {
      try {
        xiaotu::exec_sql(conn, "ROLLBACK;");
      } catch (...) {
      }
      throw;
    }
  });
}

class WalSampler {
 public:
  WalSampler(fs::path path, std::atomic<bool>& stop, std::size_t limit_bytes)
      : path_(std::move(path)), stop_(stop), limit_(limit_bytes), start_(Clock::now()) {}

  void run() {
    while (!stop_.load(std::memory_order_relaxed)) {
      std::error_code code;
      std::uintmax_t size = fs::exists(path_, code) ? fs::file_size(path_, code) : 0;
      const double at = std::chrono::duration<double>(Clock::now() - start_).count();
      {
        std::lock_guard<std::mutex> lock(mutex_);
        samples_.emplace_back(at, static_cast<std::int64_t>(size));
        if (limit_ > 0 && size > limit_) {
          exceeded_ = true;
          stop_.store(true, std::memory_order_relaxed);
        }
      }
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
  fs::path path_;
  std::atomic<bool>& stop_;
  std::size_t limit_;
  Clock::time_point start_;
  std::mutex mutex_;
  std::vector<std::pair<double, std::int64_t>> samples_;
  bool exceeded_ = false;
};

void writer_loop(xiaotu::Db& db, const Options& options, const std::vector<std::int64_t>& item_ids,
                 Stats& stats, Clock::time_point start, Clock::time_point deadline,
                 std::atomic<std::int64_t>& writes, std::atomic<std::int64_t>& errors,
                 std::atomic<std::int64_t>& busy, std::atomic<bool>& stop, int worker) {
  xiaotu::DocumentEngine engine(db);
  const std::string today = xiaotu::today_text();
  std::int64_t counter = 0;
  while (!stop.load(std::memory_order_relaxed) && Clock::now() < deadline) {
    xiaotu::DocInput input;
    input.doc_type = "SAL_OUT";
    input.warehouse_id = kDefaultWarehouse;
    input.doc_date = today;
    input.partner_id = kCustomerArchiveId;
    input.partner = "压测客户";
    input.request_id = "bench-" + std::to_string(worker) + "-" + std::to_string(counter) + "-" +
                       std::to_string(next_id());
    for (int line = 0; line < options.lines; ++line) {
      const std::int64_t item_id =
          item_ids[(worker * 7 + counter + line) % static_cast<std::int64_t>(item_ids.size())];
      input.lines.push_back(xiaotu::DocLineInput{
          .item_id = item_id, .qty = kLineQty, .price_cents = kLinePriceCents});
    }
    const auto began = Clock::now();
    try {
      engine.save_and_approve(input);
      writes.fetch_add(1, std::memory_order_relaxed);
    } catch (const xiaotu::AppError& error) {
      if (error.code() == "DB_BUSY") {
        busy.fetch_add(1, std::memory_order_relaxed);
      } else {
        errors.fetch_add(1, std::memory_order_relaxed);
      }
    } catch (...) {
      errors.fetch_add(1, std::memory_order_relaxed);
    }
    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - began).count();
    const double at = std::chrono::duration<double>(began - start).count();
    stats.add("write", at, ms);
    ++counter;
  }
}

void reader_loop(xiaotu::Db& db, const Options& options, Stats& stats, Clock::time_point start,
                 Clock::time_point deadline, std::atomic<std::int64_t>& reads,
                 std::atomic<std::int64_t>& errors, std::atomic<bool>& stop, int worker) {
  xiaotu::StockService stock(db);
  xiaotu::DocumentEngine documents(db);
  int kind = worker % 3;
  while (!stop.load(std::memory_order_relaxed) && Clock::now() < deadline) {
    const auto began = Clock::now();
    try {
      if (kind == 0) {
        stock.balances(0, 0, false);
      } else if (kind == 1) {
        xiaotu::DocListQuery query;
        query.doc_type = "SAL_OUT";
        query.page_size = 20;
        documents.list_page(query);
      } else {
        stock.ledger(0, 50);
      }
      reads.fetch_add(1, std::memory_order_relaxed);
    } catch (...) {
      errors.fetch_add(1, std::memory_order_relaxed);
    }
    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - began).count();
    const double at = std::chrono::duration<double>(began - start).count();
    stats.add("read", at, ms);
    kind = (kind + 1) % 3;
    if (options.read_think_ms > 0) {
      std::this_thread::sleep_for(
          std::chrono::microseconds(static_cast<long>(options.read_think_ms * 1000)));
    }
  }
}

// 隔离磁盘同步成本：同一条极简写事务，分别走 write（NORMAL）与 write_durable（FULL）。
void durability_probe(const fs::path& path, std::ostream& out) {
  xiaotu::Db db(path, 1, std::chrono::seconds(10));
  xiaotu::migrate(db);
  db.write_raw([&](xiaotu::Conn& conn) {
    xiaotu::exec_sql(conn, "CREATE TABLE IF NOT EXISTS probe(x INTEGER);");
  });
  auto measure = [&](bool durable, int iterations) {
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
  };
  const Summary normal = measure(false, 300);
  const Summary durable = measure(true, 300);
  out << "同步探针（单条 INSERT 事务）: NORMAL p50 " << json_number(normal.p50) << "ms  p99 "
      << json_number(normal.p99) << "ms | FULL(durable) p50 " << json_number(durable.p50)
      << "ms  p99 " << json_number(durable.p99) << "ms\n";
  out << "DURABILITY_PROBE {\"normal_p50_ms\":" << json_number(normal.p50)
      << ",\"normal_p99_ms\":" << json_number(normal.p99)
      << ",\"durable_p50_ms\":" << json_number(durable.p50)
      << ",\"durable_p99_ms\":" << json_number(durable.p99) << "}\n";
}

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

PhaseResult run_phase(const Options& options, int writers, int readers,
                      const fs::path& template_path, const fs::path& work_dir) {
  const fs::path db_path =
      work_dir / ("bench-w" + std::to_string(writers) + "-r" + std::to_string(readers) + ".db");
  std::error_code code;
  fs::remove(db_path, code);
  fs::remove(fs::path(db_path.string() + "-wal"), code);
  fs::remove(fs::path(db_path.string() + "-shm"), code);
  fs::copy_file(template_path, db_path, fs::copy_options::overwrite_existing);

  xiaotu::Db db(db_path, 4, std::chrono::seconds(10));
  Stats stats;
  std::atomic<std::int64_t> writes{0};
  std::atomic<std::int64_t> reads{0};
  std::atomic<std::int64_t> errors{0};
  std::atomic<std::int64_t> busy{0};
  std::atomic<bool> stop{false};

  std::vector<std::int64_t> item_ids;
  item_ids.reserve(options.items);
  for (int index = 0; index < options.items; ++index) item_ids.push_back(kItemIdBase + index);

  WalSampler wal(fs::path(db_path.string() + "-wal"), stop,
                 static_cast<std::size_t>(options.wal_max_mb * 1024 * 1024));
  std::thread wal_thread([&] { wal.run(); });

  const auto start = Clock::now();
  const auto deadline = start + std::chrono::duration_cast<Clock::duration>(
                                    std::chrono::duration<double>(options.warmup + options.duration));
  std::vector<std::thread> threads;
  for (int index = 0; index < writers; ++index) {
    threads.emplace_back([&, index] {
      writer_loop(db, options, item_ids, stats, start, deadline, writes, errors, busy, stop,
                  index);
    });
  }
  for (int index = 0; index < readers; ++index) {
    threads.emplace_back([&, index] {
      reader_loop(db, options, stats, start, deadline, reads, errors, stop, index);
    });
  }
  for (auto& thread : threads) thread.join();
  stop.store(true, std::memory_order_relaxed);
  wal_thread.join();

  PhaseResult result;
  result.writers = writers;
  result.readers = readers;
  result.wal = wal.result();
  result.writes = writes.load();
  result.reads = reads.load();
  result.errors = errors.load();
  result.busy = busy.load();
  result.truncated = result.wal.exceeded;

  const double window = std::max(0.001, options.duration);
  result.write = summarize(steady_values(stats, "write", options.warmup));
  result.read = summarize(steady_values(stats, "read", options.warmup));
  result.write_throughput = static_cast<double>(result.write.count) / window;
  result.read_throughput = static_cast<double>(result.read.count) / window;

  db.read([&](xiaotu::Conn& conn) {
    xiaotu::Stmt page(conn, "PRAGMA page_size;");
    if (page.step()) result.page_size = static_cast<int>(page.i64(0));
    xiaotu::Stmt auto_ckpt(conn, "PRAGMA wal_autocheckpoint;");
    if (auto_ckpt.step()) result.autocheckpoint = static_cast<int>(auto_ckpt.i64(0));
  });
  if (fs::exists(db_path, code)) result.db_bytes = static_cast<std::int64_t>(fs::file_size(db_path, code));

  return result;
}

void print_phase(const PhaseResult& result, double duration) {
  std::cout << "\n=== writers=" << result.writers << " readers=" << result.readers << " ===\n";
  std::cout << "写入 " << result.write.count << " 笔  " << result.write_throughput << "/s  avg "
            << json_number(result.write.avg) << "ms  p50 " << json_number(result.write.p50)
            << "ms  p90 " << json_number(result.write.p90) << "ms  p99 "
            << json_number(result.write.p99) << "ms  max " << json_number(result.write.max)
            << "ms\n";
  std::cout << "读取 " << result.read.count << " 次  " << result.read_throughput << "/s  avg "
            << json_number(result.read.avg) << "ms  p50 " << json_number(result.read.p50)
            << "ms  p99 " << json_number(result.read.p99) << "ms  max "
            << json_number(result.read.max) << "ms\n";
  std::cout << "WAL 峰值 " << (result.wal.peak / 1048576.0) << "MB  末值 "
            << (result.wal.final_size / 1048576.0) << "MB  回落次数 " << result.wal.drops
            << "  autocheckpoint " << result.autocheckpoint << " 页\n";
  std::cout << "错误 " << result.errors << "  DB_BUSY " << result.busy
            << "  窗口 " << duration << "s\n";
  if (result.truncated) {
    std::cout << "警告：WAL 超过 --wal-max-mb 上限，本阶段被提前截断，吞吐不可直接比较\n";
  }
  std::cout << "RESULT {\"writers\":" << result.writers << ",\"readers\":" << result.readers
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

struct PhaseSpec {
  int writers = 0;
  int readers = 0;
};

PhaseSpec parse_phase(const std::string& text) {
  PhaseSpec spec;
  std::stringstream stream(text);
  std::string item;
  while (std::getline(stream, item, ',')) {
    const auto equal = item.find('=');
    if (equal == std::string::npos) continue;
    const std::string key = item.substr(0, equal);
    const int value = std::stoi(item.substr(equal + 1));
    if (key == "writers") spec.writers = value;
    if (key == "readers") spec.readers = value;
  }
  return spec;
}

bool parse_args(int argc, char** argv, Options& options) {
  std::vector<std::string> phases;
  for (int index = 1; index < argc; ++index) {
    const std::string arg = argv[index];
    auto next = [&]() -> std::string {
      if (index + 1 >= argc) throw std::runtime_error("缺少参数值: " + arg);
      return argv[++index];
    };
    if (arg == "--writers") options.writers = std::stoi(next());
    else if (arg == "--readers") options.readers = std::stoi(next());
    else if (arg == "--duration") options.duration = std::stod(next());
    else if (arg == "--warmup") options.warmup = std::stod(next());
    else if (arg == "--lines") options.lines = std::stoi(next());
    else if (arg == "--items") options.items = std::stoi(next());
    else if (arg == "--seed-docs") options.seed_docs = std::stoi(next());
    else if (arg == "--read-think-ms") options.read_think_ms = std::stod(next());
    else if (arg == "--wal-max-mb") options.wal_max_mb = std::stod(next());
    else if (arg == "--phase") phases.push_back(next());
    else if (arg == "--db-dir") options.db_dir = next();
    else if (arg == "--keep-db") options.keep_db = true;
    else if (arg == "--help" || arg == "-h") {
      std::cout << "用法: " << argv[0]
                << " [--writers N] [--readers N] [--duration S] [--warmup S]"
                   " [--lines N] [--items N] [--seed-docs N] [--read-think-ms MS]"
                   " [--wal-max-mb MB] [--phase writers=W,readers=R ...] [--db-dir DIR]"
                   " [--keep-db]\n";
      return false;
    } else {
      throw std::runtime_error("未知参数: " + arg);
    }
  }
  if (phases.empty()) {
    options.phases.emplace_back(options.writers, options.readers);
  } else {
    for (const auto& phase : phases) {
      const auto spec = parse_phase(phase);
      options.phases.emplace_back(spec.writers, spec.readers);
    }
  }
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  Options options;
  try {
    if (!parse_args(argc, argv, options)) return 0;
  } catch (const std::exception& error) {
    std::cerr << "参数错误: " << error.what() << "\n";
    return 2;
  }
  if (options.duration <= 0 || options.warmup < 0 || options.lines < 1 || options.items < 1) {
    std::cerr << "参数非法：duration>0、warmup>=0、lines>=1、items>=1\n";
    return 2;
  }

  fs::path work_dir;
  if (!options.db_dir.empty()) {
    work_dir = options.db_dir;
  } else {
#if defined(_WIN32)
    const long long pid = static_cast<long long>(_getpid());
#else
    const long long pid = static_cast<long long>(getpid());
#endif
    work_dir = fs::temp_directory_path() / ("xiaotu-db-bench-" + std::to_string(pid));
  }
  std::error_code code;
  fs::create_directories(work_dir, code);

  const fs::path template_path = work_dir / "template.db";
  const fs::path probe_path = work_dir / "durability-probe.db";
  fs::remove(template_path, code);
  fs::remove(probe_path, code);

  std::cout << "schema=" << xiaotu::target_schema_version() << " items=" << options.items
            << " lines=" << options.lines << " seed_docs=" << options.seed_docs << "\n";

  {
    xiaotu::Db db(template_path, 4, std::chrono::seconds(10));
    xiaotu::migrate(db);
    seed_database(db, options);
    std::cout << "种子完成: " << db.durability_text() << "\n";
  }

  durability_probe(probe_path, std::cout);

  std::vector<PhaseResult> results;
  for (const auto& phase : options.phases) {
    const PhaseResult result = run_phase(options, phase.first, phase.second, template_path,
                                         work_dir);
    print_phase(result, options.duration);
    results.push_back(result);
  }

  if (!options.keep_db) {
    fs::remove(template_path, code);
    fs::remove(probe_path, code);
    for (const auto& entry : fs::directory_iterator(work_dir, code)) {
      fs::remove_all(entry.path(), code);
    }
    fs::remove(work_dir, code);
  }
  return 0;
}
