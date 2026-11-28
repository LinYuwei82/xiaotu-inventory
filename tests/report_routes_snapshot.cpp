// 报表路由注册表快照：路径唯一、权限非空、路径前缀与清单固定。
// 新增/删除/改名报表路由都必须同步更新这里的期望清单，避免静默变更。

#include <algorithm>
#include <iostream>
#include <set>
#include <string>
#include <vector>

#include "xiaotu/report_route_registry.h"

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << std::endl;
    ++failures;
  }
}

}  // namespace

int main() {
  const std::vector<xiaotu::ReportRouteSpec> specs = xiaotu::report_route_specs();

  // 清单快照：当前 16 条报表 GET 路由。
  const std::vector<std::string> expected = {
      "/api/reports/ar-ap-aging",  "/api/reports/statement",
      "/api/stock/cost-recalc",    "/api/reports/dashboard",
      "/api/reports/fund-balances", "/api/reports/fund-ledger",
      "/api/reports/goods-flow",   "/api/reports/inventory-summary",
      "/api/reports/other-flow-summary", "/api/reports/purchase-detail",
      "/api/reports/purchase-summary",   "/api/reports/sales-detail",
      "/api/reports/sales-profit", "/api/reports/sales-summary",
      "/api/reports/stock-balance", "/api/reports/stock-ledger",
  };

  check(specs.size() == expected.size(),
        "报表路由数量应为 " + std::to_string(expected.size()) + "，实际 " +
            std::to_string(specs.size()));

  std::set<std::string> paths;
  std::vector<std::string> actual;
  for (const auto& spec : specs) {
    check(!spec.path.empty(), "报表路由路径不能为空");
    check(!spec.permission.empty(), "报表路由权限不能为空: " + spec.path);
    check(spec.permission == "finance.read" || spec.permission == "stock.read",
          "报表路由权限码应为 finance.read 或 stock.read: " + spec.path + " -> " +
              spec.permission);
    check(spec.path.rfind("/api/", 0) == 0, "报表路由路径应以 /api/ 开头: " + spec.path);
    check(paths.insert(spec.path).second, "报表路由路径重复: " + spec.path);
    actual.push_back(spec.path);
  }

  std::vector<std::string> sorted_actual = actual;
  std::vector<std::string> sorted_expected = expected;
  std::sort(sorted_actual.begin(), sorted_actual.end());
  std::sort(sorted_expected.begin(), sorted_expected.end());
  check(sorted_actual == sorted_expected, "报表路由清单与快照不一致");

  // 启动期校验同样应通过（重复路径会在这里抛错）。
  try {
    xiaotu::validate_report_routes();
  } catch (const std::exception& error) {
    check(false, std::string("validate_report_routes 不应抛错: ") + error.what());
  }

  if (failures == 0) {
    std::cout << "report_routes_snapshot 全部通过（" << specs.size() << " 条）" << std::endl;
  }
  return failures == 0 ? 0 : 1;
}
