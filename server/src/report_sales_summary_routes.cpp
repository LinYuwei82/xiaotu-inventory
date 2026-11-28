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
#include "report_table.h"

namespace xiaotu {
namespace {

using namespace report_common;

nlohmann::json sales_summary_to_json(const SalesSummaryRow& row, std::int64_t total_net,
                                     bool by_salesperson) {
  nlohmann::json json{{"group_id", row.group_id},
                      {"name", row.name},
                      {"orders", row.orders},
                      {"qty", qty_text(row.qty)},
                      {"sales_cents", row.sales_cents},
                      {"return_cents", row.return_cents},
                      {"net_cents", row.net_cents},
                      {"cost_cents", row.cost_cents},
                      {"profit_cents", row.profit_cents},
                      {"margin", margin_text(row.net_cents, row.profit_cents)},
                      {"ratio", margin_text(total_net, row.net_cents)}};
  if (by_salesperson) json["customers"] = row.customers;
  return json;
}

}  // namespace

const ReportRouteSpec kReportSalesSummaryRoute{"/api/reports/sales-summary", "finance.read"};

void register_report_sales_summary_routes(httplib::Server& server, Services& services) {
  register_report_route(server, kReportSalesSummaryRoute,
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     const ReportFilter filter = parse_filter(req);
                     const bool by_salesperson =
                         req.has_param("dimension") &&
                         req.get_param_value("dimension") == "salesperson";
                     const auto rows = services.reports.sales_summary(
                         filter, by_salesperson ? "salesperson" : "customer");
                     std::int64_t total_orders = 0;
                     std::int64_t total_qty = 0;
                     std::int64_t total_sales = 0;
                     std::int64_t total_return = 0;
                     std::int64_t total_net = 0;
                     std::int64_t total_cost = 0;
                     std::int64_t total_profit = 0;
                     for (const auto& row : rows) {
                       total_orders += row.orders;
                       total_qty += row.qty;
                       total_sales += row.sales_cents;
                       total_return += row.return_cents;
                       total_net += row.net_cents;
                       total_cost += row.cost_cents;
                       total_profit += row.profit_cents;
                     }
                     const std::string title =
                         by_salesperson ? "销售报表（按业务员）" : "销售报表（按客户）";
                     const std::string subtitle =
                         period_label(filter) + "；只计已审核的销售出库与销售退货；" +
                         "退货按负数冲减；毛利按出库时的移动加权成本";
                     if (csv_requested(req) || xlsx_requested(req)) {
                       const std::vector<std::string> header =
                           by_salesperson
                               ? std::vector<std::string>{
                                     "业务员", "单数", "客户数", "销售数量", "销售额（元）",
                                     "退货额（元）", "净销售额（元）", "成本（元）",
                                     "毛利（元）", "毛利率", "销售额占比"}
                               : std::vector<std::string>{
                                     "客户", "单数", "销售数量", "销售额（元）",
                                     "退货额（元）", "净销售额（元）", "成本（元）",
                                     "毛利（元）", "毛利率", "销售额占比"};
                       const TableRow total =
                           by_salesperson
                               ? TableRow{TableCell::text_of("合计"),
                                          TableCell::integer_of(total_orders),
                                          TableCell::text_of(""),
                                          TableCell::text_of(qty_text(total_qty)),
                                          TableCell::money_of(total_sales),
                                          TableCell::money_of(total_return),
                                          TableCell::money_of(total_net),
                                          TableCell::money_of(total_cost),
                                          TableCell::money_of(total_profit),
                                          TableCell::text_of(
                                              margin_text(total_net, total_profit)),
                                          TableCell::text_of("100.00%")}
                               : TableRow{TableCell::text_of("合计"),
                                          TableCell::integer_of(total_orders),
                                          TableCell::text_of(qty_text(total_qty)),
                                          TableCell::money_of(total_sales),
                                          TableCell::money_of(total_return),
                                          TableCell::money_of(total_net),
                                          TableCell::money_of(total_cost),
                                          TableCell::money_of(total_profit),
                                          TableCell::text_of(
                                              margin_text(total_net, total_profit)),
                                          TableCell::text_of("100.00%")};
                       const ReportTable table{
                           .title = title,
                           .scope = subtitle,
                           .header = header,
                           .total = total,
                           .file_stem = by_salesperson ? "sales-salesperson"
                                                       : "sales-customer"};
                       send_report_table<SalesSummaryRow>(
                           req, res, table, rows,
                           [by_salesperson, total_net](const SalesSummaryRow& row) {
                             TableRow cells{
                                 TableCell::text_of(row.name),
                                 TableCell::integer_of(row.orders)};
                             if (by_salesperson) {
                               cells.push_back(TableCell::integer_of(row.customers));
                             }
                             cells.push_back(TableCell::text_of(qty_text(row.qty)));
                             cells.push_back(TableCell::money_of(row.sales_cents));
                             cells.push_back(TableCell::money_of(row.return_cents));
                             cells.push_back(TableCell::money_of(row.net_cents));
                             cells.push_back(TableCell::money_of(row.cost_cents));
                             cells.push_back(TableCell::money_of(row.profit_cents));
                             cells.push_back(TableCell::text_of(
                                 margin_text(row.net_cents, row.profit_cents)));
                             cells.push_back(
                                 TableCell::text_of(margin_text(total_net, row.net_cents)));
                             return cells;
                           });
                       return;
                     }
                     nlohmann::json list = nlohmann::json::array();
                     for (const auto& row : rows) {
                       list.push_back(sales_summary_to_json(row, total_net, by_salesperson));
                     }
                     nlohmann::json totals{{"orders", total_orders},
                                           {"qty", qty_text(total_qty)},
                                           {"sales_cents", total_sales},
                                           {"return_cents", total_return},
                                           {"net_cents", total_net},
                                           {"cost_cents", total_cost},
                                           {"profit_cents", total_profit},
                                           {"margin", margin_text(total_net, total_profit)}};
                     json_ok(res, nlohmann::json{{"rows", list}, {"totals", totals}});
                   });
}

}  // namespace xiaotu
