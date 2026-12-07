#include <httplib.h>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>
#include <vector>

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

std::vector<ReportColumn<PurchaseDetailRow>> purchase_detail_columns() {
  return {
      text_column<PurchaseDetailRow>("日期", "", &PurchaseDetailRow::date),
      text_column<PurchaseDetailRow>("单号", "", &PurchaseDetailRow::doc_no),
      text_column<PurchaseDetailRow>("类型", "", &PurchaseDetailRow::kind),
      text_column<PurchaseDetailRow>("供应商", "", &PurchaseDetailRow::supplier),
      text_column<PurchaseDetailRow>("商品编码", "", &PurchaseDetailRow::item_code),
      text_column<PurchaseDetailRow>("商品名称", "", &PurchaseDetailRow::item_name),
      text_column<PurchaseDetailRow>("规格", "", &PurchaseDetailRow::spec),
      text_column<PurchaseDetailRow>("单位", "", &PurchaseDetailRow::unit),
      text_column<PurchaseDetailRow>("仓库", "", &PurchaseDetailRow::warehouse_name),
      text_column<PurchaseDetailRow>(
          "数量", "",
          [](const PurchaseDetailRow& row) { return qty_text(row.qty); }),
      money_column<PurchaseDetailRow>("单价（元）", "", &PurchaseDetailRow::price_cents),
      money_column<PurchaseDetailRow>("金额（元）", "", &PurchaseDetailRow::amount_cents),
  };
}

TableRow purchase_detail_total_row(const ReportTotals& totals) {
  return {TableCell::text_of("合计"), TableCell::text_of(""), TableCell::text_of(""),
          TableCell::text_of(""), TableCell::text_of(""), TableCell::text_of(""),
          TableCell::text_of(""), TableCell::text_of(""), TableCell::text_of(""),
          TableCell::text_of(qty_text(totals.qty)), TableCell::text_of(""),
          TableCell::money_of(totals.amount_cents)};
}

nlohmann::json purchase_detail_body(const std::vector<PurchaseDetailRow>& rows,
                                    const ReportTotals& totals, const ReportFilter& filter,
                                    bool truncated) {
  nlohmann::json list = nlohmann::json::array();
  for (const auto& row : rows) {
    list.push_back(purchase_detail_to_json(row));
  }
  return nlohmann::json{{"total", totals.rows},
                        {"limit", filter.limit},
                        {"offset", filter.offset},
                        {"truncated", truncated},
                        {"rows", list},
                        {"totals",
                         {{"qty", qty_text(totals.qty)},
                          {"amount_cents", totals.amount_cents}}}};
}

}  // namespace

const ReportRouteSpec kReportPurchaseDetailRoute{"/api/reports/purchase-detail", "finance.read"};

void register_report_purchase_detail_routes(httplib::Server& server, Services& services) {
  register_report_route(server, kReportPurchaseDetailRoute,
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     ReportFilter filter = parse_filter(req);
                     const auto totals = services.purchase_reports.purchase_detail_totals(filter);
                     const std::string base_scope =
                         purchase_scope(filter) + "；共 " + std::to_string(totals.rows) + " 行";
                     // 导出不分页、不截断：边查边写，内存占用与总行数无关。
                     ReportFilter export_filter = filter;
                     export_filter.limit = 0;
                     export_filter.offset = 0;
                     const ReportView<PurchaseDetailRow> export_view{
                         .title = "采购明细",
                         .scope = base_scope + "；全部导出",
                         .columns = purchase_detail_columns(),
                         .total = purchase_detail_total_row(totals),
                         .file_stem = "purchase-detail",
                     };
                     if (send_declared_stream<PurchaseDetailRow>(
                             req, res, export_view,
                             [&services, export_filter](
                                 const std::function<bool(const PurchaseDetailRow&)>& emit) {
                               return services.purchase_reports.stream_purchase_detail(export_filter, emit);
                             })) {
                       return;
                     }
                     const auto rows = services.purchase_reports.purchase_detail(filter);
                     const std::int64_t last_row =
                         static_cast<std::int64_t>(filter.offset + rows.size());
                     json_ok(res, purchase_detail_body(rows, totals, filter, totals.rows > last_row));
                   });
}

}  // namespace xiaotu
