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
#include "report_view.h"

namespace xiaotu {

using namespace report_common;

const ReportRouteSpec kReportFundLedgerRoute{"/api/reports/fund-ledger", "finance.read"};

void register_report_fund_ledger_routes(httplib::Server& server, Services& services) {
  // 资金流水（现金日记账）：包含期初行与逐行余额，按账户 + 日期筛选。
  register_report_route(server, kReportFundLedgerRoute,
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     // account_id：数字为指定账户，0 为历史「未指定账户」，all 为全部账户。
                     std::int64_t account_id = 0;
                     if (req.has_param("account_id")) {
                       const std::string value = req.get_param_value("account_id");
                       account_id = value == "all" ? -1 : parse_id(value);
                     }
                     const std::string from =
                         req.has_param("from") ? req.get_param_value("from") : "";
                     const std::string to =
                         req.has_param("to") ? req.get_param_value("to") : "";
                     const auto rows = services.settlements.ledger(account_id, from, to);
                     const auto direction_text = [](const FundLedgerRow& row) -> std::string {
                       if (row.opening) return "期初";
                       // 撤销行金额为负，列内只显示绝对值，靠类型区分「撤销收款/付款」。
                       const bool reversed = row.note.rfind("撤销", 0) == 0;
                       if (row.direction == 1) return reversed ? "撤销收款" : "收款";
                       return reversed ? "撤销付款" : "付款";
                     };

                     const ReportView<FundLedgerRow> view{
                         .title = "资金流水",
                         .scope = "",
                         .header = {"日期", "单号", "类型", "往来单位", "结算方式", "经办人",
                                    "摘要", "收入（元）", "支出（元）", "余额（元）"},
                         .file_stem = "fund-ledger",
                         // 沿用旧格式：不写「报表/筛选条件」抬头，只输出表头与数据行。
                         .bare = true,
                         .to_table =
                             [&direction_text](const FundLedgerRow& row) {
                               return TableRow{
                                   TableCell::text_of(row.settled_on),
                                   TableCell::text_of(row.settle_no),
                                   TableCell::text_of(direction_text(row)),
                                   TableCell::text_of(row.partner_name),
                                   TableCell::text_of(method_label(row.method)),
                                   TableCell::text_of(row.operator_name),
                                   TableCell::text_of(row.note),
                                   row.opening ? TableCell::text_of("")
                                               : TableCell::money_of(row.income_cents),
                                   row.opening ? TableCell::text_of("")
                                               : TableCell::money_of(row.expense_cents),
                                   TableCell::money_of(row.balance_cents)};
                             },
                     };
                     if (send_report_table<FundLedgerRow>(req, res, table_of(view), rows,
                                                          view.to_table)) {
                       return;
                     }

                     nlohmann::json list = nlohmann::json::array();
                     for (const auto& row : rows) {
                       list.push_back({
                           {"opening", row.opening},
                           {"settled_on", row.settled_on},
                           {"settle_no", row.settle_no},
                           {"direction", row.opening ? 0 : row.direction},
                           {"direction_text", direction_text(row)},
                           {"partner_name", row.partner_name},
                           {"method", row.method},
                           {"method_text", method_label(row.method)},
                           {"operator", row.operator_name},
                           {"note", row.note},
                           {"income_cents", row.income_cents},
                           {"expense_cents", row.expense_cents},
                           {"balance_cents", row.balance_cents},
                       });
                     }
                     json_ok(res, list);
                   });


}

}  // namespace xiaotu
