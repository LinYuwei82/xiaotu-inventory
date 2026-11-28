#pragma once

#include <httplib.h>

#include <string>
#include <vector>

namespace xiaotu {

// 一条报表 GET 路由的声明：path 与 permission 只在这里登记一次，
// 路由注册、启动期校验与单测快照共用同一份描述，避免「注册了但漏写权限」。
struct ReportRouteSpec {
  std::string path;
  std::string permission;
};

// 每个报表模块导出的路由描述（定义在各 report_*_routes.cpp）。
extern const ReportRouteSpec kReportAgingRoute;
extern const ReportRouteSpec kReportStatementRoute;
extern const ReportRouteSpec kReportCostRecalcRoute;
extern const ReportRouteSpec kReportDashboardRoute;
extern const ReportRouteSpec kReportFundBalancesRoute;
extern const ReportRouteSpec kReportFundLedgerRoute;
extern const ReportRouteSpec kReportGoodsFlowRoute;
extern const ReportRouteSpec kReportInventorySummaryRoute;
extern const ReportRouteSpec kReportOtherFlowRoute;
extern const ReportRouteSpec kReportPurchaseDetailRoute;
extern const ReportRouteSpec kReportPurchaseSummaryRoute;
extern const ReportRouteSpec kReportSalesDetailRoute;
extern const ReportRouteSpec kReportSalesProfitRoute;
extern const ReportRouteSpec kReportSalesSummaryRoute;
extern const ReportRouteSpec kReportStockBalanceRoute;
extern const ReportRouteSpec kReportStockLedgerRoute;

// 报表路由注册的统一出口：校验描述与处理器后套 guard 注册。
// 描述非法（空路径/空权限）或处理器为空时抛 AppError，启动即失败。
void register_report_route(httplib::Server& server, const ReportRouteSpec& spec,
                           httplib::Server::Handler handler);

// 全部报表路由描述的快照（不依赖 Services，单测可直接调用）。
std::vector<ReportRouteSpec> report_route_specs();

// 启动期完整性校验：路径唯一、权限非空、路径以 /api/ 开头。
void validate_report_routes();

}  // namespace xiaotu
