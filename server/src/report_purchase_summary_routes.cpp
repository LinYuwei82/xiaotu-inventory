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
#include "report_table.h"

#include "report_purchase_scope.h"

namespace xiaotu {
namespace {

using namespace report_common;

nlohmann::json purchase_supplier_to_json(const PurchaseSupplierSummaryRow& row) {
  return nlohmann::json{
      {"partner_id", row.partner_id},
      {"supplier", row.supplier},
      {"in_qty", qty_text(row.in_qty)},
      {"in_amount_cents", row.in_amount_cents},
      {"return_amount_cents", row.return_amount_cents},
      {"qty", qty_text(row.qty)},
      {"amount_cents", row.amount_cents},
      {"has_inbound", row.has_inbound},
      {"avg_price_cents", row.has_inbound ? nlohmann::json(row.avg_price_cents)
                                          : nlohmann::json(nullptr)},
  };
}

nlohmann::json purchase_item_to_json(const PurchaseItemSummaryRow& row) {
  return nlohmann::json{
      {"item_id", row.item_id},
      {"item_code", row.item_code},
      {"item_name", row.item_name},
      {"spec", row.spec},
      {"unit", row.unit},
      {"in_qty", qty_text(row.in_qty)},
      {"in_amount_cents", row.in_amount_cents},
      {"return_amount_cents", row.return_amount_cents},
      {"qty", qty_text(row.qty)},
      {"amount_cents", row.amount_cents},
      {"has_inbound", row.has_inbound},
      {"avg_price_cents", row.has_inbound ? nlohmann::json(row.avg_price_cents)
                                          : nlohmann::json(nullptr)},
  };
}

nlohmann::json purchase_totals_to_json(const PurchaseSummaryTotals& totals) {
  return nlohmann::json{
      {"in_qty", qty_text(totals.in_qty)},
      {"in_amount_cents", totals.in_amount_cents},
      {"return_amount_cents", totals.return_amount_cents},
      {"qty", qty_text(totals.qty)},
      {"amount_cents", totals.amount_cents},
      {"has_inbound", totals.has_inbound},
      {"avg_price_cents", totals.has_inbound ? nlohmann::json(totals.avg_price_cents)
                                             : nlohmann::json(nullptr)},
  };
}

}  // namespace

const ReportRouteSpec kReportPurchaseSummaryRoute{"/api/reports/purchase-summary", "finance.read"};

void register_report_purchase_summary_routes(httplib::Server& server, Services& services) {
  // 采购汇总：by=supplier（默认）按供应商名称升序，by=item 按商品编码升序。
  register_report_route(server, kReportPurchaseSummaryRoute,
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     const ReportFilter filter = parse_filter(req);
                     const std::string by =
                         req.has_param("by") ? req.get_param_value("by") : std::string("supplier");
                     const bool by_item = by == "item";
                     const auto totals = services.reports.purchase_summary_totals(filter);
                     const std::string scope = purchase_scope(filter) + "；维度 " +
                                               (by_item ? "按商品" : "按供应商") +
                                               "；均价 = 入库金额 ÷ 入库数量（只计入库，退货不参与）";

                     if (by_item) {
                       const auto rows = services.reports.purchase_summary_by_item(filter);
                       if (csv_requested(req) || xlsx_requested(req)) {
                         const ReportTable table{
                             .title = "采购汇总（按商品）",
                             .scope = scope,
                             .header = {"商品编码", "商品名称", "规格", "单位", "入库数量",
                                        "入库金额（元）", "退货额（元）", "净数量",
                                        "净金额（元）", "入库均价（元）"},
                             .total = {TableCell::text_of("合计"),
                                       TableCell::text_of(""), TableCell::text_of(""),
                                       TableCell::text_of(""),
                                       TableCell::text_of(qty_text(totals.in_qty)),
                                       TableCell::money_of(totals.in_amount_cents),
                                       TableCell::money_of(totals.return_amount_cents),
                                       TableCell::text_of(qty_text(totals.qty)),
                                       TableCell::money_of(totals.amount_cents),
                                       totals.has_inbound
                                           ? TableCell::money_of(totals.avg_price_cents)
                                           : TableCell::text_of("—")},
                             .file_stem = "purchase-summary-item"};
                         send_report_table<PurchaseItemSummaryRow>(
                             req, res, table, rows,
                             [](const PurchaseItemSummaryRow& row) {
                               return TableRow{
                                   TableCell::text_of(row.item_code),
                                   TableCell::text_of(row.item_name),
                                   TableCell::text_of(row.spec),
                                   TableCell::text_of(row.unit),
                                   TableCell::text_of(qty_text(row.in_qty)),
                                   TableCell::money_of(row.in_amount_cents),
                                   TableCell::money_of(row.return_amount_cents),
                                   TableCell::text_of(qty_text(row.qty)),
                                   TableCell::money_of(row.amount_cents),
                                   row.has_inbound
                                       ? TableCell::money_of(row.avg_price_cents)
                                       : TableCell::text_of("—")};
                             });
                         return;
                       }
                       nlohmann::json list = nlohmann::json::array();
                       for (const auto& row : rows) {
                         list.push_back(purchase_item_to_json(row));
                       }
                       json_ok(res, nlohmann::json{{"rows", list},
                                                   {"totals", purchase_totals_to_json(totals)}});
                       return;
                     }

                     const auto rows = services.reports.purchase_summary_by_supplier(filter);
                     if (csv_requested(req) || xlsx_requested(req)) {
                       const ReportTable table{
                           .title = "采购汇总（按供应商）",
                           .scope = scope,
                           .header = {"供应商", "入库数量", "入库金额（元）", "退货额（元）",
                                      "净数量", "净金额（元）", "入库均价（元）"},
                           .total = {TableCell::text_of("合计"),
                                     TableCell::text_of(qty_text(totals.in_qty)),
                                     TableCell::money_of(totals.in_amount_cents),
                                     TableCell::money_of(totals.return_amount_cents),
                                     TableCell::text_of(qty_text(totals.qty)),
                                     TableCell::money_of(totals.amount_cents),
                                     totals.has_inbound
                                         ? TableCell::money_of(totals.avg_price_cents)
                                         : TableCell::text_of("—")},
                           .file_stem = "purchase-summary-supplier"};
                       send_report_table<PurchaseSupplierSummaryRow>(
                           req, res, table, rows,
                           [](const PurchaseSupplierSummaryRow& row) {
                             return TableRow{
                                 TableCell::text_of(row.supplier),
                                 TableCell::text_of(qty_text(row.in_qty)),
                                 TableCell::money_of(row.in_amount_cents),
                                 TableCell::money_of(row.return_amount_cents),
                                 TableCell::text_of(qty_text(row.qty)),
                                 TableCell::money_of(row.amount_cents),
                                 row.has_inbound
                                     ? TableCell::money_of(row.avg_price_cents)
                                     : TableCell::text_of("—")};
                           });
                       return;
                     }
                     nlohmann::json list = nlohmann::json::array();
                     for (const auto& row : rows) {
                       list.push_back(purchase_supplier_to_json(row));
                     }
                     json_ok(res, nlohmann::json{{"rows", list},
                                                 {"totals", purchase_totals_to_json(totals)}});
                   });
}

}  // namespace xiaotu
