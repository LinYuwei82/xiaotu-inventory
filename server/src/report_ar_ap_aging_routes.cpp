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
namespace {

using namespace report_common;

nlohmann::json aging_to_json(const AgingRow& row) {
  return nlohmann::json{
      {"partner_key", row.partner_key},
      {"partner_name", row.partner_name},
      {"direction", row.direction},
      {"total_cents", row.total_cents},
      {"not_due_cents", row.not_due_cents},
      {"d1_30_cents", row.d1_30_cents},
      {"d31_60_cents", row.d31_60_cents},
      {"d61_90_cents", row.d61_90_cents},
      {"d90_plus_cents", row.d90_plus_cents},
  };
}

}  // namespace

const ReportRouteSpec kReportAgingRoute{"/api/reports/ar-ap-aging", "finance.read"};

void register_report_aging_routes(httplib::Server& server, Services& services) {
  register_report_route(server, kReportAgingRoute,
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     int direction = 0;
                     if (req.has_param("direction")) {
                       const std::string value = req.get_param_value("direction");
                       direction = value == "-1" || value == "AP" ? -1 : 1;
                     }
                     const std::string as_of = req.has_param("as_of")
                                                   ? req.get_param_value("as_of")
                                                   : today_text();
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
                     if (csv_requested(req) || xlsx_requested(req)) {
                       const ReportTable table{
                           .title = "应收应付余额与账龄",
                           .scope = std::string("方向 ") +
                                    (direction == -1 ? "应付" : "应收") + "；截止日 " + as_of +
                                    "；仅统计 v7 迁移后审核的单据"
                                    "；按截止日时点还原：业务日期晚于截止日不计入，"
                                    "核销按核销日期还原",
                           .header = {"往来单位", "方向", "合计（元）", "未到期（元）",
                                      "1-30 天（元）", "31-60 天（元）", "61-90 天（元）",
                                      "90 天以上（元）"},
                           .total = {TableCell::text_of("合计"),
                                     TableCell::text_of(""),
                                     TableCell::money_of(aging_total),
                                     TableCell::money_of(aging_not_due),
                                     TableCell::money_of(aging_d1_30),
                                     TableCell::money_of(aging_d31_60),
                                     TableCell::money_of(aging_d61_90),
                                     TableCell::money_of(aging_d90_plus)},
                           .file_stem = "ar-ap-aging"};
                       send_report_table<AgingRow>(
                           req, res, table, rows, [direction](const AgingRow& row) {
                             return TableRow{
                                 TableCell::text_of(row.partner_name.empty()
                                                        ? row.partner_key
                                                        : row.partner_name),
                                 TableCell::text_of(row.direction == -1 ? "应付" : "应收"),
                                 TableCell::money_of(row.total_cents),
                                 TableCell::money_of(row.not_due_cents),
                                 TableCell::money_of(row.d1_30_cents),
                                 TableCell::money_of(row.d31_60_cents),
                                 TableCell::money_of(row.d61_90_cents),
                                 TableCell::money_of(row.d90_plus_cents)};
                           });
                       return;
                     }
                     nlohmann::json list = nlohmann::json::array();
                     for (const auto& row : rows) {
                       list.push_back(aging_to_json(row));
                     }
                     json_ok(res, list);
                   });
}

}  // namespace xiaotu
