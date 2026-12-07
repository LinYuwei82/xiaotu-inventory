#pragma once

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <latch>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include "core_fixture.h"
#include "xiaotu/audit.h"
#include "xiaotu/backup.h"
#include "xiaotu/context.h"
#include "xiaotu/cost_recalc.h"
#include "xiaotu/customer_service.h"
#include "xiaotu/document.h"
#include "xiaotu/edition.h"
#include "xiaotu/error.h"
#include "xiaotu/finance_service.h"
#include "xiaotu/gen/customer_service.h"
#include "xiaotu/gen/employee_service.h"
#include "xiaotu/gen/item_service.h"
#include "xiaotu/gen/supplier_service.h"
#include "xiaotu/gen/unit_service.h"
#include "xiaotu/gen/warehouse_service.h"
#include "xiaotu/ids.h"
#include "xiaotu/item_category.h"
#include "xiaotu/log.h"
#include "xiaotu/migrations.h"
#include "xiaotu/partner_merge.h"
#include "xiaotu/partner_preview.h"
#include "xiaotu/partner_resolve.h"
#include "xiaotu/password.h"
#include "xiaotu/permissions.h"
#include "xiaotu/print_template.h"
#include "xiaotu/qty.h"
#include "xiaotu/report_service.h"
#include "xiaotu/setting_service.h"
#include "xiaotu/settlement_service.h"
#include "xiaotu/stock_service.h"
#include "xiaotu/user_service.h"

namespace xiaotu::test_core {

inline const std::string kToday = xiaotu::test_support::today();
inline const std::string kMonthStart = xiaotu::test_support::month_start();
inline const std::string kTodayYmd = xiaotu::test_support::today_ymd();
inline const std::string kFarFuture = "2099-12-31";

// 早期主库场景创建、最后统一软删除的档案 id。集中传递是为了保留原测试的
// 清理顺序，而不是让各阶段隐式依赖某个局部变量仍然存活。
struct SharedIds {
  std::int64_t initial_item = 0;
  std::int64_t categorized = 0;
  std::int64_t purchased = 0;
  std::int64_t supplier = 0;
  std::int64_t supplier_item = 0;
  std::int64_t bottled = 0;
  std::int64_t customer = 0;
  std::int64_t sales_item = 0;
  std::int64_t report_item = 0;
  std::int64_t edge_supplier = 0;
  std::int64_t edge_stock_supplier = 0;
  std::int64_t only_return = 0;
  std::int64_t higher_return = 0;
  std::int64_t equal_qty = 0;
  std::int64_t returned = 0;
  std::int64_t sales_returned = 0;
  std::int64_t draft_item = 0;
  std::int64_t decimal_item = 0;
};

using Stage = void (*)(Fixture&, SharedIds&);

}  // namespace xiaotu::test_core
