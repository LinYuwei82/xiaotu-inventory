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
#include "report_view.h"

namespace xiaotu {

using namespace report_common;

const ReportRouteSpec kReportSalesProfitRoute{"/api/reports/sales-profit", "finance.read"};

void register_report_sales_profit_routes(httplib::Server& server, Services& services) {
  register_report_route(server, kReportSalesProfitRoute,
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     EditionPolicy::instance().require("report.profit");
                     const ReportFilter filter = parse_filter(req);
                     const auto rows = services.reports.sales_profit(filter);
                     const auto settings = services.settings.load();
                     // 数量跨单位不可加总；合计行汇总收入、成本、毛利并重算毛利率。
                     std::int64_t profit_revenue = 0;
                     std::int64_t profit_cost = 0;
                     std::int64_t profit_total = 0;
                     for (const auto& row : rows) {
                       profit_revenue += row.revenue_cents;
                       profit_cost += row.cost_cents;
                       profit_total += row.profit_cents;
                     }
                     const ReportView<SalesProfitRow> view{
                         .title = "销售毛利",
                         .scope = period_label(filter) + "；" +
                                  dimension_label(filter.item_id, "商品") + "；客户 " +
                                  (filter.customer_id == 0
                                       ? std::string("全部")
                                       : "ID " + std::to_string(filter.customer_id)) +
                                  "；收入取单据金额，成本取审核写入的库存流水，"
                                  "已反审核单据不计入；成本口径 " +
                                  cost_basis_label(settings),
                         .columns =
                             {
                                 json_column<SalesProfitRow>("item_id", &SalesProfitRow::item_id),
                                 text_column<SalesProfitRow>("商品编码", "item_code",
                                                             &SalesProfitRow::item_code),
                                 text_column<SalesProfitRow>("商品名称", "item_name",
                                                             &SalesProfitRow::item_name),
                                 text_column<SalesProfitRow>("单位", "unit",
                                                             &SalesProfitRow::unit),
                                 text_column<SalesProfitRow>(
                                     "销售数量", "qty",
                                     [](const SalesProfitRow& row) {
                                       return qty_text(row.qty);
                                     }),
                                 money_column<SalesProfitRow>("销售收入（元）", "revenue_cents",
                                                              &SalesProfitRow::revenue_cents),
                                 money_column<SalesProfitRow>("销售成本（元）", "cost_cents",
                                                              &SalesProfitRow::cost_cents),
                                 money_column<SalesProfitRow>("毛利（元）", "profit_cents",
                                                              &SalesProfitRow::profit_cents),
                                 // 毛利率只出现在导出，JSON 不带此字段。
                                 ReportColumn<SalesProfitRow>{
                                     .header = "毛利率",
                                     .cell =
                                         [](const SalesProfitRow& row) {
                                           return TableCell::text_of(margin_text(
                                               row.revenue_cents, row.profit_cents));
                                         },
                                 },
                                 // 每行标注当前成本口径与切换日，避免拿切换前后的毛利直接比较。
                                 json_column<SalesProfitRow>(
                                     "cost_basis",
                                     [cost_basis = settings.cost_basis](const SalesProfitRow&) {
                                       return cost_basis;
                                     }),
                                 json_column<SalesProfitRow>(
                                     "cost_basis_changed_at",
                                     [changed_at = settings.cost_basis_changed_at](
                                         const SalesProfitRow&) { return changed_at; }),
                             },
                         .total = {TableCell::text_of("合计"),
                                   TableCell::text_of(""), TableCell::text_of(""),
                                   TableCell::text_of(""),
                                   TableCell::money_of(profit_revenue),
                                   TableCell::money_of(profit_cost),
                                   TableCell::money_of(profit_total),
                                   TableCell::text_of(
                                       margin_text(profit_revenue, profit_total))},
                         .file_stem = "sales-profit",
                     };
                     respond_declared(req, res, view, rows);
                   });


}

}  // namespace xiaotu
