#include <httplib.h>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>
#include <vector>

#include "xiaotu/edition.h"
#include "xiaotu/http_guard.h"
#include "xiaotu/report_route_registry.h"
#include "xiaotu/http_json.h"
#include "xiaotu/qty.h"
#include "xiaotu/report_service.h"
#include "xiaotu/services.h"

#include "report_common.h"
#include "report_params.h"
#include "report_view.h"

namespace xiaotu {

const ReportRouteSpec kReportDashboardRoute{"/api/reports/dashboard", "finance.read"};

void register_report_dashboard_routes(httplib::Server& server, Services& services) {
  register_report_route(server, kReportDashboardRoute,
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     EditionPolicy::instance().require("report.dashboard");
                     const report_common::ReportParams params(req);
                     const std::string today = params.text("today", today_text());
                     const auto result = services.dashboards.dashboard(today);
                     const nlohmann::json debtors = report_common::rows_json(
                         result.top_debtors, [](const auto& debtor) {
                           return nlohmann::json{{"partner_id", debtor.partner_id},
                                                 {"name", debtor.name},
                                                 {"outstanding_cents",
                                                  debtor.outstanding_cents}};
                         });
                     json_ok(res, nlohmann::json{
                                     {"as_of", result.today},
                                     {"month_start", result.month_start},
                                     {"today",
                                      {{"sales_cents", result.today_sales_cents},
                                       {"return_cents", result.today_return_cents},
                                       {"net_cents", result.today_sales_cents -
                                                         result.today_return_cents},
                                       {"cost_cents", result.today_cost_cents},
                                       {"profit_cents", result.today_profit_cents}}},
                                     {"month",
                                      {{"sales_cents", result.month_sales_cents},
                                       {"return_cents", result.month_return_cents},
                                       {"net_cents", result.month_sales_cents -
                                                         result.month_return_cents},
                                       {"cost_cents", result.month_cost_cents},
                                       {"profit_cents", result.month_profit_cents}}},
                                     {"stock_value_cents", result.stock_value_cents},
                                     {"top_debtors", debtors}});
                   });
}

}  // namespace xiaotu
