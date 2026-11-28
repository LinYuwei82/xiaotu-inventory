#include "xiaotu/report_route_registry.h"

#include <set>
#include <string>
#include <utility>
#include <vector>

#include "xiaotu/error.h"
#include "xiaotu/http_guard.h"

namespace xiaotu {
namespace {

void require_valid(const ReportRouteSpec& spec) {
  if (spec.path.empty()) {
    throw AppError("ROUTE_INVALID", "报表路由缺少路径");
  }
  if (spec.permission.empty()) {
    throw AppError("ROUTE_INVALID", "报表路由缺少权限码: " + spec.path);
  }
  if (spec.path.rfind("/api/", 0) != 0) {
    throw AppError("ROUTE_INVALID", "报表路由路径应以 /api/ 开头: " + spec.path);
  }
}

}  // namespace

void register_report_route(httplib::Server& server, const ReportRouteSpec& spec,
                           httplib::Server::Handler handler) {
  require_valid(spec);
  if (!handler) {
    throw AppError("ROUTE_INVALID", "报表路由缺少处理器: " + spec.path);
  }
  server.Get(spec.path, guard(spec.permission, std::move(handler)));
}

std::vector<ReportRouteSpec> report_route_specs() {
  return {
      kReportAgingRoute,          kReportStatementRoute,
      kReportCostRecalcRoute,     kReportDashboardRoute,
      kReportFundBalancesRoute,   kReportFundLedgerRoute,
      kReportGoodsFlowRoute,      kReportInventorySummaryRoute,
      kReportOtherFlowRoute,      kReportPurchaseDetailRoute,
      kReportPurchaseSummaryRoute, kReportSalesDetailRoute,
      kReportSalesProfitRoute,    kReportSalesSummaryRoute,
      kReportStockBalanceRoute,   kReportStockLedgerRoute,
  };
}

void validate_report_routes() {
  std::set<std::string> paths;
  for (const ReportRouteSpec& spec : report_route_specs()) {
    require_valid(spec);
    if (!paths.insert(spec.path).second) {
      throw AppError("ROUTE_DUPLICATE", "报表路由路径重复: " + spec.path);
    }
  }
}

}  // namespace xiaotu
