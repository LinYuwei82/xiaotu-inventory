// 压测器内部共享常量与时钟。
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>

#include "xiaotu/ids.h"

namespace db_bench {

namespace fs = std::filesystem;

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

using Clock = std::chrono::steady_clock;

inline std::int64_t next_id() { return xiaotu::next_id(); }

}  // namespace db_bench
