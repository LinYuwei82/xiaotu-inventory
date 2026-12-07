// 真实业务读写工作循环。
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/document.h"
#include "xiaotu/error.h"
#include "xiaotu/stock_service.h"

#include "common.h"
#include "options.h"
#include "stats.h"

namespace db_bench {

inline xiaotu::DocInput make_write_input(const Options& options, int worker,
                                         std::int64_t counter,
                                         const std::vector<std::int64_t>& item_ids,
                                         const std::string& today) {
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
  return input;
}

inline void record_operation(Stats& stats, const char* key, Clock::time_point began,
                             Clock::time_point start) {
  const double ms = std::chrono::duration<double, std::milli>(Clock::now() - began).count();
  const double at = std::chrono::duration<double>(began - start).count();
  stats.add(key, at, ms);
}

inline void count_write_result(const xiaotu::AppError& error,
                               std::atomic<std::int64_t>& errors,
                               std::atomic<std::int64_t>& busy) {
  if (error.code() == "DB_BUSY") {
    busy.fetch_add(1, std::memory_order_relaxed);
  } else {
    errors.fetch_add(1, std::memory_order_relaxed);
  }
}

inline void writer_loop(xiaotu::Db& db, const Options& options,
                        const std::vector<std::int64_t>& item_ids, Stats& stats,
                        Clock::time_point start, Clock::time_point deadline,
                        std::atomic<std::int64_t>& writes, std::atomic<std::int64_t>& errors,
                        std::atomic<std::int64_t>& busy, std::atomic<bool>& stop, int worker) {
  xiaotu::DocumentEngine engine(db);
  const std::string today = xiaotu::today_text();
  std::int64_t counter = 0;
  while (!stop.load(std::memory_order_relaxed) && Clock::now() < deadline) {
    xiaotu::DocInput input = make_write_input(options, worker, counter, item_ids, today);
    const auto began = Clock::now();
    try {
      engine.save_and_approve(input);
      writes.fetch_add(1, std::memory_order_relaxed);
    } catch (const xiaotu::AppError& error) {
      count_write_result(error, errors, busy);
    } catch (...) {
      errors.fetch_add(1, std::memory_order_relaxed);
    }
    record_operation(stats, "write", began, start);
    ++counter;
  }
}

inline void execute_read(int kind, xiaotu::StockService& stock,
                         xiaotu::DocumentEngine& documents) {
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
}

inline void reader_loop(xiaotu::Db& db, const Options& options, Stats& stats,
                        Clock::time_point start, Clock::time_point deadline,
                        std::atomic<std::int64_t>& reads, std::atomic<std::int64_t>& errors,
                        std::atomic<bool>& stop, int worker) {
  xiaotu::StockService stock(db);
  xiaotu::DocumentEngine documents(db);
  int kind = worker % 3;
  while (!stop.load(std::memory_order_relaxed) && Clock::now() < deadline) {
    const auto began = Clock::now();
    try {
      execute_read(kind, stock, documents);
      reads.fetch_add(1, std::memory_order_relaxed);
    } catch (...) {
      errors.fetch_add(1, std::memory_order_relaxed);
    }
    record_operation(stats, "read", began, start);
    kind = (kind + 1) % 3;
    if (options.read_think_ms > 0) {
      std::this_thread::sleep_for(
          std::chrono::microseconds(static_cast<long>(options.read_think_ms * 1000)));
    }
  }
}

}  // namespace db_bench
