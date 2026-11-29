#include <httplib.h>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>

#include "xiaotu/http_guard.h"
#include "xiaotu/report_route_registry.h"
#include "xiaotu/http_json.h"
#include "xiaotu/qty.h"
#include "xiaotu/report_service.h"
#include "xiaotu/services.h"

#include "report_common.h"
#include "report_view.h"

#include "report_purchase_scope.h"

namespace xiaotu {

using namespace report_common;

// 采购报表口径说明：入库与退货同表，退货按负数冲减，只统计已审核单据。
std::string purchase_scope(const ReportFilter& filter) {
  return period_label(filter) + "；" + dimension_label(filter.supplier_id, "供应商") + "；" +
         dimension_label(filter.item_id, "商品") + "；" +
         dimension_label(filter.warehouse_id, "仓库") +
         "；包含采购入库与采购退货，退货数量与金额按负数冲减，仅统计已审核单据";
}

namespace {

nlohmann::json purchase_detail_to_json(const PurchaseDetailRow& row) {
  return nlohmann::json{
      {"date", row.date},
      {"doc_no", row.doc_no},
      {"kind", row.kind},
      {"supplier", row.supplier},
      {"item_id", row.item_id},
      {"item_code", row.item_code},
      {"item_name", row.item_name},
      {"spec", row.spec},
      {"unit", row.unit},
      {"warehouse_name", row.warehouse_name},
      {"qty", qty_text(row.qty)},
      {"price_cents", row.price_cents},
      {"amount_cents", row.amount_cents},
  };
}

}  // namespace

const ReportRouteSpec kReportPurchaseDetailRoute{"/api/reports/purchase-detail", "finance.read"};

void register_report_purchase_detail_routes(httplib::Server& server, Services& services) {
  register_report_route(server, kReportPurchaseDetailRoute,
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     ReportFilter filter = parse_filter(req);
                     const auto totals = services.reports.purchase_detail_totals(filter);
                     const std::string base_scope =
                         purchase_scope(filter) + "；共 " + std::to_string(totals.rows) + " 行";
                     // 导出不分页、不截断：边查边写，内存占用与总行数无关。
                     ReportFilter export_filter = filter;
                     export_filter.limit = 0;
                     export_filter.offset = 0;
                     const ReportView<PurchaseDetailRow> export_view{
                         .title = "采购明细",
                         .scope = base_scope + "；全部导出",
                         .header = {"日期", "单号", "类型", "供应商", "商品编码",
                                    "商品名称", "规格", "单位", "仓库", "数量",
                                    "单价（元）", "金额（元）"},
                         .total = {TableCell::text_of("合计"),
                                   TableCell::text_of(""), TableCell::text_of(""),
                                   TableCell::text_of(""), TableCell::text_of(""),
                                   TableCell::text_of(""), TableCell::text_of(""),
                                   TableCell::text_of(""), TableCell::text_of(""),
                                   TableCell::text_of(qty_text(totals.qty)),
                                   TableCell::text_of(""),
                                   TableCell::money_of(totals.amount_cents)},
                         .file_stem = "purchase-detail",
                         .to_table =
                             [](const PurchaseDetailRow& row) {
                               return TableRow{
                                   TableCell::text_of(row.date),
                                   TableCell::text_of(row.doc_no),
                                   TableCell::text_of(row.kind),
                                   TableCell::text_of(row.supplier),
                                   TableCell::text_of(row.item_code),
                                   TableCell::text_of(row.item_name),
                                   TableCell::text_of(row.spec),
                                   TableCell::text_of(row.unit),
                                   TableCell::text_of(row.warehouse_name),
                                   TableCell::text_of(qty_text(row.qty)),
                                   TableCell::money_of(row.price_cents),
                                   TableCell::money_of(row.amount_cents)};
                             },
                     };
                     if (send_declared_stream<PurchaseDetailRow>(
                             req, res, export_view,
                             [&services, export_filter](
                                 const std::function<bool(const PurchaseDetailRow&)>& emit) {
                               return services.reports.stream_purchase_detail(export_filter, emit);
                             })) {
                       return;
                     }
                     const auto rows = services.reports.purchase_detail(filter);
                     const std::int64_t last_row =
                         static_cast<std::int64_t>(filter.offset + rows.size());
                     const bool truncated = totals.rows > last_row;
                     const std::string scope =
                         base_scope +
                         (rows.empty() ? std::string()
                                       : "，当前显示第 " +
                                             std::to_string(filter.offset + 1) + "–" +
                                             std::to_string(last_row) + " 行") +
                         (truncated ? "；可翻页或导出查看全部" : std::string());
                     nlohmann::json list = nlohmann::json::array();
                     for (const auto& row : rows) {
                       list.push_back(purchase_detail_to_json(row));
                     }
                     json_ok(res, nlohmann::json{{"total", totals.rows},
                                                 {"limit", filter.limit},
                                                 {"offset", filter.offset},
                                                 {"truncated", truncated},
                                                 {"rows", list},
                                                 {"totals",
                                                  {{"qty", qty_text(totals.qty)},
                                                   {"amount_cents", totals.amount_cents}}}});
                   });


}

}  // namespace xiaotu
