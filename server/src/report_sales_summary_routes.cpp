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
namespace {

using namespace report_common;

// 列声明的唯一来源：按维度追加「客户数」，导出表头与 JSON 键同时生成。
std::vector<ReportColumn<SalesSummaryRow>> sales_summary_columns(bool by_salesperson,
                                                                 std::int64_t total_net) {
  std::vector<ReportColumn<SalesSummaryRow>> columns{
      json_column<SalesSummaryRow>("group_id", &SalesSummaryRow::group_id),
      text_column<SalesSummaryRow>(by_salesperson ? "业务员" : "客户", "name",
                                   &SalesSummaryRow::name),
      integer_column<SalesSummaryRow>("单数", "orders", &SalesSummaryRow::orders),
  };
  if (by_salesperson) {
    columns.push_back(integer_column<SalesSummaryRow>("客户数", "customers",
                                                      &SalesSummaryRow::customers));
  }
  columns.push_back(text_column<SalesSummaryRow>(
      "销售数量", "qty",
      [](const SalesSummaryRow& row) { return qty_text(row.qty); }));
  columns.push_back(money_column<SalesSummaryRow>("销售额（元）", "sales_cents",
                                                  &SalesSummaryRow::sales_cents));
  columns.push_back(money_column<SalesSummaryRow>("退货额（元）", "return_cents",
                                                  &SalesSummaryRow::return_cents));
  columns.push_back(money_column<SalesSummaryRow>("净销售额（元）", "net_cents",
                                                  &SalesSummaryRow::net_cents));
  columns.push_back(money_column<SalesSummaryRow>("成本（元）", "cost_cents",
                                                  &SalesSummaryRow::cost_cents));
  columns.push_back(money_column<SalesSummaryRow>("毛利（元）", "profit_cents",
                                                  &SalesSummaryRow::profit_cents));
  columns.push_back(text_column<SalesSummaryRow>(
      "毛利率", "margin",
      [](const SalesSummaryRow& row) { return margin_text(row.net_cents, row.profit_cents); }));
  columns.push_back(text_column<SalesSummaryRow>(
      "销售额占比", "ratio",
      [total_net](const SalesSummaryRow& row) { return margin_text(total_net, row.net_cents); }));
  return columns;
}

}  // namespace

const ReportRouteSpec kReportSalesSummaryRoute{"/api/reports/sales-summary", "finance.read"};

void register_report_sales_summary_routes(httplib::Server& server, Services& services) {
  register_report_route(server, kReportSalesSummaryRoute,
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     const ReportFilter filter = parse_filter(req);
                     const ReportParams params(req);
                     const bool by_salesperson = params.text("dimension") == "salesperson";
                     const auto rows = services.sales_reports.sales_summary(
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
                     const ReportView<SalesSummaryRow> view{
                         .title = title,
                         .scope = subtitle,
                         .columns = sales_summary_columns(by_salesperson, total_net),
                         .total = total,
                         .file_stem = by_salesperson ? "sales-salesperson" : "sales-customer",
                         .to_totals =
                             [total_orders, total_qty, total_sales, total_return, total_net,
                              total_cost, total_profit]() {
                               return nlohmann::json{
                                   {"orders", total_orders},
                                   {"qty", qty_text(total_qty)},
                                   {"sales_cents", total_sales},
                                   {"return_cents", total_return},
                                   {"net_cents", total_net},
                                   {"cost_cents", total_cost},
                                   {"profit_cents", total_profit},
                                   {"margin", margin_text(total_net, total_profit)}};
                             },
                     };
                     respond_declared(req, res, view, rows);
                   });
}

}  // namespace xiaotu
