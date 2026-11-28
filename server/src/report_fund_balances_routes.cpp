#include <httplib.h>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>

#include "xiaotu/error.h"
#include "xiaotu/http_guard.h"
#include "xiaotu/report_route_registry.h"
#include "xiaotu/http_json.h"
#include "xiaotu/qty.h"
#include "xiaotu/report_service.h"
#include "xiaotu/services.h"

#include "report_common.h"
#include "report_table.h"

namespace xiaotu {

using namespace report_common;

const ReportRouteSpec kReportFundBalancesRoute{"/api/reports/fund-balances", "finance.read"};

void register_report_fund_balances_routes(httplib::Server& server, Services& services) {
  // 账户余额一览：期初 + 累计收入 − 累计支出。
  register_report_route(server, kReportFundBalancesRoute,
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     const std::string as_of =
                         req.has_param("as_of") ? req.get_param_value("as_of") : "";
                     const auto rows = services.settlements.account_balances(as_of);
                     const std::string scope =
                         "截至 " + (as_of.empty() ? std::string("今天") : as_of) +
                         "；期初 + 累计收入 − 累计支出";
                     if (csv_requested(req) || xlsx_requested(req)) {
                       const ReportTable table{
                           .title = "账户余额一览",
                           .scope = scope,
                           .header = {"账户编码", "账户名称", "类型", "期初（元）",
                                      "累计收入（元）", "累计支出（元）", "余额（元）"},
                           .file_stem = "fund-balances"};
                       send_report_table<FundBalanceRow>(
                           req, res, table, rows, [](const FundBalanceRow& row) {
                             return TableRow{
                                 TableCell::text_of(row.code),
                                 TableCell::text_of(row.name),
                                 TableCell::text_of(method_label(row.kind)),
                                 TableCell::money_of(row.opening_cents),
                                 TableCell::money_of(row.inflow_cents),
                                 TableCell::money_of(row.outflow_cents),
                                 TableCell::money_of(row.balance_cents)};
                           });
                       return;
                     }
                     nlohmann::json list = nlohmann::json::array();
                     for (const auto& row : rows) {
                       list.push_back({
                           {"id", row.id},
                           {"code", row.code},
                           {"name", row.name},
                           {"kind", row.kind},
                           {"kind_text", method_label(row.kind)},
                           {"opening_cents", row.opening_cents},
                           {"inflow_cents", row.inflow_cents},
                           {"outflow_cents", row.outflow_cents},
                           {"balance_cents", row.balance_cents},
                       });
                     }
                     json_ok(res, list);
                   });
}

}  // namespace xiaotu
