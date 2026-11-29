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

const ReportRouteSpec kReportAgingRoute{"/api/reports/ar-ap-aging", "finance.read"};

void register_report_aging_routes(httplib::Server& server, Services& services) {
  register_report_route(server, kReportAgingRoute,
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     const ReportParams params(req);
                     int direction = 0;
                     if (params.has("direction")) {
                       const std::string value = params.text("direction");
                       direction = value == "-1" || value == "AP" ? -1 : 1;
                     }
                     const std::string as_of = params.text("as_of", today_text());
                     const auto rows = services.reports.ar_ap_aging(direction, as_of);
                     // 合计行按当前截止日的全量分组求和。
                     std::int64_t aging_total = 0;
                     std::int64_t aging_not_due = 0;
                     std::int64_t aging_d1_30 = 0;
                     std::int64_t aging_d31_60 = 0;
                     std::int64_t aging_d61_90 = 0;
                     std::int64_t aging_d90_plus = 0;
                     for (const auto& row : rows) {
                       aging_total += row.total_cents;
                       aging_not_due += row.not_due_cents;
                       aging_d1_30 += row.d1_30_cents;
                       aging_d31_60 += row.d31_60_cents;
                       aging_d61_90 += row.d61_90_cents;
                       aging_d90_plus += row.d90_plus_cents;
                     }
                     res.set_header(kArApScopeHeader, kArApScope);
                     const ReportView<AgingRow> view{
                         .title = "应收应付余额与账龄",
                         .scope = std::string("方向 ") +
                                  (direction == -1 ? "应付" : "应收") + "；截止日 " + as_of +
                                  "；仅统计 v7 迁移后审核的单据"
                                  "；按截止日时点还原：业务日期晚于截止日不计入，"
                                  "核销按核销日期还原",
                         .columns =
                             {
                                 json_column<AgingRow>("partner_key", &AgingRow::partner_key),
                                 // 导出显示名称（缺名回退编号），JSON 保留原始名称。
                                 ReportColumn<AgingRow>{
                                     .header = "往来单位",
                                     .cell =
                                         [](const AgingRow& row) {
                                           return TableCell::text_of(
                                               row.partner_name.empty() ? row.partner_key
                                                                        : row.partner_name);
                                         },
                                     .json_key = "partner_name",
                                     .json =
                                         [](const AgingRow& row) {
                                           return nlohmann::json(row.partner_name);
                                         },
                                 },
                                 ReportColumn<AgingRow>{
                                     .header = "方向",
                                     .cell =
                                         [](const AgingRow& row) {
                                           return TableCell::text_of(
                                               row.direction == -1 ? "应付" : "应收");
                                         },
                                     .json_key = "direction",
                                     .json =
                                         [](const AgingRow& row) {
                                           return nlohmann::json(row.direction);
                                         },
                                 },
                                 money_column<AgingRow>("合计（元）", "total_cents",
                                                        &AgingRow::total_cents),
                                 money_column<AgingRow>("未到期（元）", "not_due_cents",
                                                        &AgingRow::not_due_cents),
                                 money_column<AgingRow>("1-30 天（元）", "d1_30_cents",
                                                        &AgingRow::d1_30_cents),
                                 money_column<AgingRow>("31-60 天（元）", "d31_60_cents",
                                                        &AgingRow::d31_60_cents),
                                 money_column<AgingRow>("61-90 天（元）", "d61_90_cents",
                                                        &AgingRow::d61_90_cents),
                                 money_column<AgingRow>("90 天以上（元）", "d90_plus_cents",
                                                        &AgingRow::d90_plus_cents),
                             },
                         .total = {TableCell::text_of("合计"),
                                   TableCell::text_of(""),
                                   TableCell::money_of(aging_total),
                                   TableCell::money_of(aging_not_due),
                                   TableCell::money_of(aging_d1_30),
                                   TableCell::money_of(aging_d31_60),
                                   TableCell::money_of(aging_d61_90),
                                   TableCell::money_of(aging_d90_plus)},
                         .file_stem = "ar-ap-aging",
                     };
                     respond_declared(req, res, view, rows);
                   });
}

}  // namespace xiaotu
