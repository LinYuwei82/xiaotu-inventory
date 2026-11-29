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
#include "report_params.h"
#include "report_view.h"

#include "report_purchase_scope.h"

namespace xiaotu {
namespace {

using namespace report_common;

// 入库均价：有入库才显示金额，否则导出「—」、JSON 为 null。
template <typename Row>
ReportColumn<Row> inbound_avg_price_column(std::int64_t Row::*price, bool Row::*has_inbound) {
  return ReportColumn<Row>{
      .header = "入库均价（元）",
      .cell =
          [price, has_inbound](const Row& row) {
            return row.*has_inbound ? TableCell::money_of(row.*price)
                                    : TableCell::text_of("—");
          },
      .json_key = "avg_price_cents",
      .json =
          [price, has_inbound](const Row& row) -> nlohmann::json {
            return row.*has_inbound ? nlohmann::json(row.*price) : nlohmann::json(nullptr);
          },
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
                     const ReportParams params(req);
                     const std::string by = params.text("by", "supplier");
                     const bool by_item = by == "item";
                     const auto totals = services.reports.purchase_summary_totals(filter);
                     const std::string scope = purchase_scope(filter) + "；维度 " +
                                               (by_item ? "按商品" : "按供应商") +
                                               "；均价 = 入库金额 ÷ 入库数量（只计入库，退货不参与）";

                     if (by_item) {
                       const auto rows = services.reports.purchase_summary_by_item(filter);
                       const ReportView<PurchaseItemSummaryRow> view{
                           .title = "采购汇总（按商品）",
                           .scope = scope,
                           .columns =
                               {
                                   json_column<PurchaseItemSummaryRow>(
                                       "item_id", &PurchaseItemSummaryRow::item_id),
                                   text_column<PurchaseItemSummaryRow>(
                                       "商品编码", "item_code",
                                       &PurchaseItemSummaryRow::item_code),
                                   text_column<PurchaseItemSummaryRow>(
                                       "商品名称", "item_name",
                                       &PurchaseItemSummaryRow::item_name),
                                   text_column<PurchaseItemSummaryRow>(
                                       "规格", "spec", &PurchaseItemSummaryRow::spec),
                                   text_column<PurchaseItemSummaryRow>(
                                       "单位", "unit", &PurchaseItemSummaryRow::unit),
                                   text_column<PurchaseItemSummaryRow>(
                                       "入库数量", "in_qty",
                                       [](const PurchaseItemSummaryRow& row) {
                                         return qty_text(row.in_qty);
                                       }),
                                   money_column<PurchaseItemSummaryRow>(
                                       "入库金额（元）", "in_amount_cents",
                                       &PurchaseItemSummaryRow::in_amount_cents),
                                   money_column<PurchaseItemSummaryRow>(
                                       "退货额（元）", "return_amount_cents",
                                       &PurchaseItemSummaryRow::return_amount_cents),
                                   text_column<PurchaseItemSummaryRow>(
                                       "净数量", "qty",
                                       [](const PurchaseItemSummaryRow& row) {
                                         return qty_text(row.qty);
                                       }),
                                   money_column<PurchaseItemSummaryRow>(
                                       "净金额（元）", "amount_cents",
                                       &PurchaseItemSummaryRow::amount_cents),
                                   json_column<PurchaseItemSummaryRow>(
                                       "has_inbound", &PurchaseItemSummaryRow::has_inbound),
                                   inbound_avg_price_column<PurchaseItemSummaryRow>(
                                       &PurchaseItemSummaryRow::avg_price_cents,
                                       &PurchaseItemSummaryRow::has_inbound),
                               },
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
                           .file_stem = "purchase-summary-item",
                           .to_totals = [totals]() { return purchase_totals_to_json(totals); },
                       };
                       respond_declared(req, res, view, rows);
                       return;
                     }

                     const auto rows = services.reports.purchase_summary_by_supplier(filter);
                     const ReportView<PurchaseSupplierSummaryRow> view{
                         .title = "采购汇总（按供应商）",
                         .scope = scope,
                         .columns =
                             {
                                 json_column<PurchaseSupplierSummaryRow>(
                                     "partner_id", &PurchaseSupplierSummaryRow::partner_id),
                                 text_column<PurchaseSupplierSummaryRow>(
                                     "供应商", "supplier", &PurchaseSupplierSummaryRow::supplier),
                                 text_column<PurchaseSupplierSummaryRow>(
                                     "入库数量", "in_qty",
                                     [](const PurchaseSupplierSummaryRow& row) {
                                       return qty_text(row.in_qty);
                                     }),
                                 money_column<PurchaseSupplierSummaryRow>(
                                     "入库金额（元）", "in_amount_cents",
                                     &PurchaseSupplierSummaryRow::in_amount_cents),
                                 money_column<PurchaseSupplierSummaryRow>(
                                     "退货额（元）", "return_amount_cents",
                                     &PurchaseSupplierSummaryRow::return_amount_cents),
                                 text_column<PurchaseSupplierSummaryRow>(
                                     "净数量", "qty",
                                     [](const PurchaseSupplierSummaryRow& row) {
                                       return qty_text(row.qty);
                                     }),
                                 money_column<PurchaseSupplierSummaryRow>(
                                     "净金额（元）", "amount_cents",
                                     &PurchaseSupplierSummaryRow::amount_cents),
                                 json_column<PurchaseSupplierSummaryRow>(
                                     "has_inbound",
                                     &PurchaseSupplierSummaryRow::has_inbound),
                                 inbound_avg_price_column<PurchaseSupplierSummaryRow>(
                                     &PurchaseSupplierSummaryRow::avg_price_cents,
                                     &PurchaseSupplierSummaryRow::has_inbound),
                             },
                         .total = {TableCell::text_of("合计"),
                                   TableCell::text_of(qty_text(totals.in_qty)),
                                   TableCell::money_of(totals.in_amount_cents),
                                   TableCell::money_of(totals.return_amount_cents),
                                   TableCell::text_of(qty_text(totals.qty)),
                                   TableCell::money_of(totals.amount_cents),
                                   totals.has_inbound
                                       ? TableCell::money_of(totals.avg_price_cents)
                                       : TableCell::text_of("—")},
                         .file_stem = "purchase-summary-supplier",
                         .to_totals = [totals]() { return purchase_totals_to_json(totals); },
                     };
                     respond_declared(req, res, view, rows);
                   });
}

}  // namespace xiaotu
