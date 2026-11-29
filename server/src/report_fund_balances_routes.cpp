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
#include "report_params.h"
#include "report_view.h"

namespace xiaotu {

using namespace report_common;

const ReportRouteSpec kReportFundBalancesRoute{"/api/reports/fund-balances", "finance.read"};

void register_report_fund_balances_routes(httplib::Server& server, Services& services) {
  // 账户余额一览：期初 + 累计收入 − 累计支出。
  register_report_route(server, kReportFundBalancesRoute,
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     const ReportParams params(req);
                     const std::string as_of = params.text("as_of");
                     const auto rows = services.settlements.account_balances(as_of);
                     const std::string scope =
                         "截至 " + (as_of.empty() ? std::string("今天") : as_of) +
                         "；期初 + 累计收入 − 累计支出";
                     const ReportView<FundBalanceRow> view{
                         .title = "账户余额一览",
                         .scope = scope,
                         .columns =
                             {
                                 json_column<FundBalanceRow>("id", &FundBalanceRow::id),
                                 text_column<FundBalanceRow>("账户编码", "code",
                                                             &FundBalanceRow::code),
                                 text_column<FundBalanceRow>("账户名称", "name",
                                                             &FundBalanceRow::name),
                                 // 导出显示类型中文名，JSON 额外给出原始值与中文名。
                                 ReportColumn<FundBalanceRow>{
                                     .header = "类型",
                                     .cell =
                                         [](const FundBalanceRow& row) {
                                           return TableCell::text_of(method_label(row.kind));
                                         },
                                     .json_key = "kind",
                                     .json =
                                         [](const FundBalanceRow& row) {
                                           return nlohmann::json(row.kind);
                                         },
                                 },
                                 json_column<FundBalanceRow>(
                                     "kind_text",
                                     [](const FundBalanceRow& row) {
                                       return method_label(row.kind);
                                     }),
                                 money_column<FundBalanceRow>("期初（元）", "opening_cents",
                                                              &FundBalanceRow::opening_cents),
                                 money_column<FundBalanceRow>("累计收入（元）", "inflow_cents",
                                                              &FundBalanceRow::inflow_cents),
                                 money_column<FundBalanceRow>("累计支出（元）", "outflow_cents",
                                                              &FundBalanceRow::outflow_cents),
                                 money_column<FundBalanceRow>("余额（元）", "balance_cents",
                                                              &FundBalanceRow::balance_cents),
                             },
                         .file_stem = "fund-balances",
                     };
                     respond_declared(req, res, view, rows);
                   });
}

}  // namespace xiaotu
