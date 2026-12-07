#include <httplib.h>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>
#include <string_view>

#include "xiaotu/error.h"
#include "xiaotu/http_guard.h"
#include "xiaotu/report_route_registry.h"
#include "xiaotu/http_json.h"
#include "xiaotu/models.h"
#include "xiaotu/qty.h"
#include "xiaotu/report_service.h"
#include "xiaotu/services.h"

#include "report_common.h"
#include "report_params.h"
#include "report_view.h"

namespace xiaotu {
namespace {

using namespace report_common;

std::string other_flow_scope(const ReportFilter& filter) {
  return period_label(filter) + "；" +
         dimension_label(filter.warehouse_id, "仓库") + "；业务类型 " +
         (filter.biz_category.empty() ? std::string("全部")
                                      : biz_category_label(filter.biz_category)) +
         "；仅统计已审核的其他出入库，出库数量与金额取绝对值";
}

}  // namespace

const ReportRouteSpec kReportOtherFlowRoute{"/api/reports/other-flow-summary", "stock.read"};

void register_report_other_flow_routes(httplib::Server& server, Services& services) {
  // 其他出入库按业务类型汇总：入库与出库分列，固定顺序赠品/期初/领用/报损/其他。
  register_report_route(server, kReportOtherFlowRoute,
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     ReportFilter filter = parse_filter(req);
                     const ReportParams params(req);
                     if (params.has("biz_category")) {
                       filter.biz_category = params.text("biz_category");
                     }
                     const auto rows = services.stock_reports.other_flow_summary(filter);
                     const std::string scope = other_flow_scope(filter);
                     const ReportView<OtherFlowSummaryRow> view{
                         .title = "其他出入库汇总",
                         .scope = scope,
                         .columns =
                             {
                                 ReportColumn<OtherFlowSummaryRow>{
                                     .header = "业务类型",
                                     .cell =
                                         [](const OtherFlowSummaryRow& row) {
                                           return TableCell::text_of(
                                               biz_category_label(row.category));
                                         },
                                     .json_key = "category",
                                     .json =
                                         [](const OtherFlowSummaryRow& row) {
                                           return nlohmann::json(row.category);
                                         },
                                 },
                                 text_column<OtherFlowSummaryRow>(
                                     "入库数量", "in_qty",
                                     [](const OtherFlowSummaryRow& row) {
                                       return qty_text(row.in_qty);
                                     }),
                                 money_column<OtherFlowSummaryRow>(
                                     "入库金额（元）", "in_amount_cents",
                                     &OtherFlowSummaryRow::in_amount_cents),
                                 text_column<OtherFlowSummaryRow>(
                                     "出库数量", "out_qty",
                                     [](const OtherFlowSummaryRow& row) {
                                       return qty_text(row.out_qty);
                                     }),
                                 money_column<OtherFlowSummaryRow>(
                                     "出库金额（元）", "out_amount_cents",
                                     &OtherFlowSummaryRow::out_amount_cents),
                             },
                         .file_stem = "other-flow-summary",
                     };
                     respond_declared(req, res, view, rows);
                   });
}

}  // namespace xiaotu
