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
#include "report_view.h"

namespace xiaotu {

using namespace report_common;

const ReportRouteSpec kReportGoodsFlowRoute{"/api/reports/goods-flow", "stock.read"};

void register_report_goods_flow_routes(httplib::Server& server, Services& services) {
  register_report_route(server, kReportGoodsFlowRoute,
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     const ReportFilter filter = parse_filter(req);
                     const auto rows = services.stock_reports.goods_flow(filter);
                     // 数量跨单位不可加总，合计行只汇总收入 / 发出 / 其他调整金额。
                     std::int64_t flow_in_amount = 0;
                     std::int64_t flow_out_amount = 0;
                     std::int64_t flow_adjust_amount = 0;
                     for (const auto& row : rows) {
                       flow_in_amount += row.in_amount_cents;
                       flow_out_amount += row.out_amount_cents;
                       flow_adjust_amount += row.adjust_amount_cents;
                     }
                     const ReportView<GoodsFlowRow> view{
                         .title = "收发明细",
                         .scope = period_label(filter) + "；" +
                                  dimension_label(filter.warehouse_id, "仓库") +
                                  "；数量跨单位不可加总，合计只汇总金额；"
                                  "数量为 0、只动金额的流水单列「其他调整」",
                         .columns =
                             {
                                 json_column<GoodsFlowRow>("item_id", &GoodsFlowRow::item_id),
                                 text_column<GoodsFlowRow>("商品编码", "item_code",
                                                           &GoodsFlowRow::item_code),
                                 text_column<GoodsFlowRow>("商品名称", "item_name",
                                                           &GoodsFlowRow::item_name),
                                 text_column<GoodsFlowRow>("单位", "unit", &GoodsFlowRow::unit),
                                 text_column<GoodsFlowRow>("仓库编码", "warehouse_code",
                                                           &GoodsFlowRow::warehouse_code),
                                 text_column<GoodsFlowRow>("仓库名称", "warehouse_name",
                                                           &GoodsFlowRow::warehouse_name),
                                 text_column<GoodsFlowRow>(
                                     "期初数量", "opening_qty",
                                     [](const GoodsFlowRow& row) {
                                       return qty_text(row.opening_qty);
                                     }),
                                 text_column<GoodsFlowRow>(
                                     "收入数量", "in_qty",
                                     [](const GoodsFlowRow& row) { return qty_text(row.in_qty); }),
                                 text_column<GoodsFlowRow>(
                                     "发出数量", "out_qty",
                                     [](const GoodsFlowRow& row) { return qty_text(row.out_qty); }),
                                 text_column<GoodsFlowRow>(
                                     "期末数量", "closing_qty",
                                     [](const GoodsFlowRow& row) {
                                       return qty_text(row.closing_qty);
                                     }),
                                 money_column<GoodsFlowRow>("收入金额（元）", "in_amount_cents",
                                                            &GoodsFlowRow::in_amount_cents),
                                 money_column<GoodsFlowRow>("发出金额（元）", "out_amount_cents",
                                                            &GoodsFlowRow::out_amount_cents),
                                 money_column<GoodsFlowRow>("其他调整（元）", "adjust_amount_cents",
                                                            &GoodsFlowRow::adjust_amount_cents),
                             },
                         .total = {TableCell::text_of("合计"),
                                   TableCell::text_of(""), TableCell::text_of(""),
                                   TableCell::text_of(""), TableCell::text_of(""),
                                   TableCell::text_of(""), TableCell::text_of(""),
                                   TableCell::text_of(""), TableCell::text_of(""),
                                   TableCell::money_of(flow_in_amount),
                                   TableCell::money_of(flow_out_amount),
                                   TableCell::money_of(flow_adjust_amount)},
                         .file_stem = "goods-flow",
                     };
                     respond_declared(req, res, view, rows);
                   });


}

}  // namespace xiaotu
