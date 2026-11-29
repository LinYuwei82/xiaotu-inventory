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
namespace {

using namespace report_common;

nlohmann::json sales_detail_to_json(const SalesDetailRow& row) {
  return nlohmann::json{{"date", row.date},
                        {"doc_no", row.doc_no},
                        {"customer", row.customer},
                        {"salesperson", row.salesperson},
                        {"item_code", row.item_code},
                        {"item_name", row.item_name},
                        {"spec", row.spec},
                        {"unit", row.unit},
                        {"qty", qty_text(row.qty)},
                        {"price_cents", row.price_cents},
                        {"amount_cents", row.amount_cents},
                        {"cost_cents", row.cost_cents},
                        {"profit_cents", row.amount_cents - row.cost_cents}};
}

}  // namespace

const ReportRouteSpec kReportSalesDetailRoute{"/api/reports/sales-detail", "finance.read"};

void register_report_sales_detail_routes(httplib::Server& server, Services& services) {
  register_report_route(server, kReportSalesDetailRoute,
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     ReportFilter filter = parse_filter(req);
                     const auto totals = services.reports.sales_detail_totals(filter);
                     const std::string title = "销售明细";
                     const std::string scope =
                         period_label(filter) + "；只计已审核的销售出库与销售退货；共 " +
                         std::to_string(totals.rows) + " 行";
                     // 导出不分页、不截断：边查边写，内存占用与总行数无关。
                     ReportFilter export_filter = filter;
                     export_filter.limit = 0;
                     export_filter.offset = 0;
                     const ReportView<SalesDetailRow> export_view{
                         .title = title,
                         .scope = scope + "；全部导出",
                         .columns =
                             {
                                 text_column<SalesDetailRow>("日期", "", &SalesDetailRow::date),
                                 text_column<SalesDetailRow>("单号", "", &SalesDetailRow::doc_no),
                                 text_column<SalesDetailRow>("客户", "",
                                                             &SalesDetailRow::customer),
                                 text_column<SalesDetailRow>("业务员", "",
                                                             &SalesDetailRow::salesperson),
                                 text_column<SalesDetailRow>("商品编码", "",
                                                             &SalesDetailRow::item_code),
                                 text_column<SalesDetailRow>("商品名称", "",
                                                             &SalesDetailRow::item_name),
                                 text_column<SalesDetailRow>("规格", "", &SalesDetailRow::spec),
                                 text_column<SalesDetailRow>("单位", "", &SalesDetailRow::unit),
                                 text_column<SalesDetailRow>(
                                     "数量", "",
                                     [](const SalesDetailRow& row) {
                                       return qty_text(row.qty);
                                     }),
                                 money_column<SalesDetailRow>("单价（元）", "",
                                                              &SalesDetailRow::price_cents),
                                 money_column<SalesDetailRow>("金额（元）", "",
                                                              &SalesDetailRow::amount_cents),
                                 money_column<SalesDetailRow>("成本（元）", "",
                                                              &SalesDetailRow::cost_cents),
                                 money_column<SalesDetailRow>(
                                     "毛利（元）", "",
                                     [](const SalesDetailRow& row) {
                                       return row.amount_cents - row.cost_cents;
                                     }),
                             },
                         .total = {TableCell::text_of("合计"),
                                   TableCell::text_of(""), TableCell::text_of(""),
                                   TableCell::text_of(""), TableCell::text_of(""),
                                   TableCell::text_of(""), TableCell::text_of(""),
                                   TableCell::text_of(""),
                                   TableCell::text_of(qty_text(totals.qty)),
                                   TableCell::text_of(""),
                                   TableCell::money_of(totals.amount_cents),
                                   TableCell::money_of(totals.cost_cents),
                                   TableCell::money_of(totals.profit_cents)},
                         .file_stem = "sales-detail",
                     };
                     if (send_declared_stream<SalesDetailRow>(
                             req, res, export_view,
                             [&services, export_filter](
                                 const std::function<bool(const SalesDetailRow&)>& emit) {
                               return services.reports.stream_sales_detail(export_filter, emit);
                             })) {
                       return;
                     }
                     const auto rows = services.reports.sales_detail(filter, "customer");
                     nlohmann::json list = nlohmann::json::array();
                     for (const auto& row : rows) list.push_back(sales_detail_to_json(row));
                     json_ok(res, nlohmann::json{
                                     {"rows", list},
                                     {"total", totals.rows},
                                     {"limit", filter.limit},
                                     {"offset", filter.offset},
                                     {"totals",
                                      {{"qty", qty_text(totals.qty)},
                                       {"amount_cents", totals.amount_cents},
                                       {"cost_cents", totals.cost_cents},
                                       {"profit_cents", totals.profit_cents}}}});
                   });


}

}  // namespace xiaotu
