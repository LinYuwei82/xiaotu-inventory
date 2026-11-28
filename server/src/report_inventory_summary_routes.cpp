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
#include "report_table.h"

namespace xiaotu {
namespace {

using namespace report_common;

nlohmann::json summary_to_json(const InventorySummaryRow& row) {
  return nlohmann::json{
      {"item_id", row.item_id},
      {"item_code", row.item_code},
      {"item_name", row.item_name},
      {"unit", row.unit},
      {"opening_qty", qty_text(row.opening_qty)},
      {"in_qty", qty_text(row.in_qty)},
      {"out_qty", qty_text(row.out_qty)},
      {"closing_qty", qty_text(row.closing_qty)},
      {"opening_amount_cents", row.opening_amount_cents},
      {"in_amount_cents", row.in_amount_cents},
      {"out_amount_cents", row.out_amount_cents},
      {"adjust_amount_cents", row.adjust_amount_cents},
      {"closing_amount_cents", row.closing_amount_cents},
  };
}

}  // namespace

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
                     if (csv_requested(req) || xlsx_requested(req)) {
                       const ReportTable table{
                           .title = "进销存汇总",
                           .scope = period_label(filter) + "；" +
                                    dimension_label(filter.item_id, "商品") + "；" +
                                    dimension_label(filter.warehouse_id, "仓库") +
                                    "；按商品跨仓库汇总；数量跨单位不可加总，合计只汇总金额；"
                                    "数量为 0、只动金额的流水单列「其他调整」",
                           .header = {"商品编码", "商品名称", "单位", "期初数量",
                                      "期初金额（元）", "入库数量", "入库金额（元）",
                                      "出库数量", "出库金额（元）", "其他调整（元）",
                                      "期末数量", "期末金额（元）"},
                           .total = {TableCell::text_of("合计"),
                                     TableCell::text_of(""), TableCell::text_of(""),
                                     TableCell::text_of(""),
                                     TableCell::money_of(sum_opening),
                                     TableCell::text_of(""),
                                     TableCell::money_of(sum_in), TableCell::text_of(""),
                                     TableCell::money_of(sum_out),
                                     TableCell::money_of(sum_adjust), TableCell::text_of(""),
                                     TableCell::money_of(sum_closing)},
                           .file_stem = "inventory-summary"};
                       send_report_table<InventorySummaryRow>(
                           req, res, table, rows, [](const InventorySummaryRow& row) {
                             return TableRow{
                                 TableCell::text_of(row.item_code),
                                 TableCell::text_of(row.item_name),
                                 TableCell::text_of(row.unit),
                                 TableCell::text_of(qty_text(row.opening_qty)),
                                 TableCell::money_of(row.opening_amount_cents),
                                 TableCell::text_of(qty_text(row.in_qty)),
                                 TableCell::money_of(row.in_amount_cents),
                                 TableCell::text_of(qty_text(row.out_qty)),
                                 TableCell::money_of(row.out_amount_cents),
                                 TableCell::money_of(row.adjust_amount_cents),
                                 TableCell::text_of(qty_text(row.closing_qty)),
                                 TableCell::money_of(row.closing_amount_cents)};
                           });
                       return;
                     }
                     nlohmann::json list = nlohmann::json::array();
                     for (const auto& row : rows) {
                       list.push_back(summary_to_json(row));
                     }
                     json_ok(res, list);
                   });
}

}  // namespace xiaotu
