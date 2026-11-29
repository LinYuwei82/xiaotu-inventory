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

const ReportRouteSpec kReportInventorySummaryRoute{"/api/reports/inventory-summary", "stock.read"};

void register_report_inventory_summary_routes(httplib::Server& server, Services& services) {
  register_report_route(server, kReportInventorySummaryRoute,
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     const ReportFilter filter = parse_filter(req);
                     const auto rows = services.reports.inventory_summary(filter);
                     // 数量跨单位不可加总，合计行只汇总五个金额列。
                     std::int64_t sum_opening = 0;
                     std::int64_t sum_in = 0;
                     std::int64_t sum_out = 0;
                     std::int64_t sum_adjust = 0;
                     std::int64_t sum_closing = 0;
                     for (const auto& row : rows) {
                       sum_opening += row.opening_amount_cents;
                       sum_in += row.in_amount_cents;
                       sum_out += row.out_amount_cents;
                       sum_adjust += row.adjust_amount_cents;
                       sum_closing += row.closing_amount_cents;
                     }
                     const ReportView<InventorySummaryRow> view{
                         .title = "进销存汇总",
                         .scope = period_label(filter) + "；" +
                                  dimension_label(filter.item_id, "商品") + "；" +
                                  dimension_label(filter.warehouse_id, "仓库") +
                                  "；按商品跨仓库汇总；数量跨单位不可加总，合计只汇总金额；"
                                  "数量为 0、只动金额的流水单列「其他调整」",
                         .columns =
                             {
                                 json_column<InventorySummaryRow>("item_id",
                                                                  &InventorySummaryRow::item_id),
                                 text_column<InventorySummaryRow>("商品编码", "item_code",
                                                                  &InventorySummaryRow::item_code),
                                 text_column<InventorySummaryRow>("商品名称", "item_name",
                                                                  &InventorySummaryRow::item_name),
                                 text_column<InventorySummaryRow>("单位", "unit",
                                                                  &InventorySummaryRow::unit),
                                 text_column<InventorySummaryRow>(
                                     "期初数量", "opening_qty",
                                     [](const InventorySummaryRow& row) {
                                       return qty_text(row.opening_qty);
                                     }),
                                 money_column<InventorySummaryRow>(
                                     "期初金额（元）", "opening_amount_cents",
                                     &InventorySummaryRow::opening_amount_cents),
                                 text_column<InventorySummaryRow>(
                                     "入库数量", "in_qty",
                                     [](const InventorySummaryRow& row) {
                                       return qty_text(row.in_qty);
                                     }),
                                 money_column<InventorySummaryRow>(
                                     "入库金额（元）", "in_amount_cents",
                                     &InventorySummaryRow::in_amount_cents),
                                 text_column<InventorySummaryRow>(
                                     "出库数量", "out_qty",
                                     [](const InventorySummaryRow& row) {
                                       return qty_text(row.out_qty);
                                     }),
                                 money_column<InventorySummaryRow>(
                                     "出库金额（元）", "out_amount_cents",
                                     &InventorySummaryRow::out_amount_cents),
                                 money_column<InventorySummaryRow>(
                                     "其他调整（元）", "adjust_amount_cents",
                                     &InventorySummaryRow::adjust_amount_cents),
                                 text_column<InventorySummaryRow>(
                                     "期末数量", "closing_qty",
                                     [](const InventorySummaryRow& row) {
                                       return qty_text(row.closing_qty);
                                     }),
                                 money_column<InventorySummaryRow>(
                                     "期末金额（元）", "closing_amount_cents",
                                     &InventorySummaryRow::closing_amount_cents),
                             },
                         .total = {TableCell::text_of("合计"),
                                   TableCell::text_of(""), TableCell::text_of(""),
                                   TableCell::text_of(""),
                                   TableCell::money_of(sum_opening),
                                   TableCell::text_of(""),
                                   TableCell::money_of(sum_in), TableCell::text_of(""),
                                   TableCell::money_of(sum_out),
                                   TableCell::money_of(sum_adjust), TableCell::text_of(""),
                                   TableCell::money_of(sum_closing)},
                         .file_stem = "inventory-summary",
                     };
                     respond_declared(req, res, view, rows);
                   });
}

}  // namespace xiaotu
