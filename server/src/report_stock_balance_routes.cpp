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

using namespace report_common;

const ReportRouteSpec kReportStockBalanceRoute{"/api/reports/stock-balance", "stock.read"};

void register_report_stock_balance_routes(httplib::Server& server, Services& services) {
  register_report_route(server, kReportStockBalanceRoute,
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     const ReportParams params(req);
                     const std::int64_t warehouse_id = params.id("warehouse_id");
                     const std::int64_t item_id = params.id("item_id");
                     const bool hide_zero = params.flag("hide_zero");
                     const auto rows = services.stock.balances(warehouse_id, item_id, hide_zero);
                     // 数量跨单位不可加总，合计行只汇总金额并标注行数。
                     std::int64_t balance_amount = 0;
                     for (const auto& row : rows) balance_amount += row.amount_cents;
                     const std::string balance_total_label =
                         "合计 " + std::to_string(rows.size()) + " 行";
                     const std::string scope =
                         dimension_label(warehouse_id, "仓库") + "；" +
                         dimension_label(item_id, "商品") +
                         (hide_zero ? "；隐藏零库存" : "；包含零库存") +
                         "；数量跨单位不可加总，合计只汇总金额";
                     const ReportView<StockBalanceRow> view{
                         .title = "库存余额表",
                         .scope = scope,
                         .columns =
                             {
                                 json_column<StockBalanceRow>("item_id",
                                                              &StockBalanceRow::item_id),
                                 text_column<StockBalanceRow>("商品编码", "item_code",
                                                              &StockBalanceRow::item_code),
                                 text_column<StockBalanceRow>("商品名称", "item_name",
                                                              &StockBalanceRow::item_name),
                                 text_column<StockBalanceRow>("单位", "unit",
                                                              &StockBalanceRow::unit),
                                 text_column<StockBalanceRow>("仓库编码", "warehouse_code",
                                                              &StockBalanceRow::warehouse_code),
                                 text_column<StockBalanceRow>("仓库名称", "warehouse_name",
                                                              &StockBalanceRow::warehouse_name),
                                 text_column<StockBalanceRow>(
                                     "数量", "qty",
                                     [](const StockBalanceRow& row) {
                                       return qty_text(row.qty);
                                     }),
                                 money_column<StockBalanceRow>("金额（元）", "amount_cents",
                                                               &StockBalanceRow::amount_cents),
                             },
                         .total = {TableCell::text_of(balance_total_label),
                                   TableCell::text_of(""), TableCell::text_of(""),
                                   TableCell::text_of(""), TableCell::text_of(""),
                                   TableCell::text_of(""),
                                   TableCell::money_of(balance_amount)},
                         .file_stem = "stock-balance",
                     };
                     respond_declared(req, res, view, rows);
                   });


}

}  // namespace xiaotu
