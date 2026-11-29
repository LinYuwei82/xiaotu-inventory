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

// 库存流水的类型标签：盘盈/盘亏与各种 *_REVERSE 统一转成中文，导出与页面口径一致。
std::string stock_biz_label(const std::string& biz_type) {
  if (biz_type == "REVERSE") return "反审核回冲";
  constexpr std::string_view kReverse = "_REVERSE";
  if (biz_type.size() > kReverse.size() &&
      biz_type.compare(biz_type.size() - kReverse.size(), kReverse.size(), kReverse) == 0) {
    return stock_biz_label(biz_type.substr(0, biz_type.size() - kReverse.size())) + "回冲";
  }
  if (biz_type == "PUR_IN") return "采购入库";
  if (biz_type == "PUR_RET") return "采购退货";
  if (biz_type == "SAL_OUT") return "销售出库";
  if (biz_type == "SAL_RET") return "销售退货";
  if (biz_type == "OTH_IN") return "其他入库";
  if (biz_type == "OTH_OUT") return "其他出库";
  if (biz_type == "STK_TRF") return "调拨出库";
  if (biz_type == "STK_TRF_IN") return "调拨入库";
  if (biz_type == "STK_CNT_IN") return "盘盈";
  if (biz_type == "STK_CNT_OUT") return "盘亏";
  if (biz_type == "STK_CNT") return "盘点调整";
  if (biz_type == "CST_ADJ") return "成本调整";
  return biz_type;
}

bool is_reverse_biz(const std::string& biz_type) {
  return biz_type == "REVERSE" || (biz_type.size() > 8 &&
                                   biz_type.compare(biz_type.size() - 8, 8, "_REVERSE") == 0);
}

// 反审核回冲按操作日入账，但必须带上原单据日期，否则跨期回冲无法追溯。
std::string ledger_biz_label(const LedgerDetailRow& row) {
  const std::string label = stock_biz_label(row.biz_type);
  if (is_reverse_biz(row.biz_type) && !row.doc_date.empty()) {
    return label + "（原单 " + row.doc_date + "）";
  }
  return label;
}

nlohmann::json ledger_to_json(const LedgerDetailRow& row) {
  return nlohmann::json{
      {"id", row.id},
      {"biz_time", row.biz_time},
      {"biz_type", row.biz_type},
      {"biz_type_label", ledger_biz_label(row)},
      {"is_reverse", is_reverse_biz(row.biz_type)},
      {"biz_category", row.biz_category},
      {"doc_no", row.doc_no},
      {"doc_date", row.doc_date},
      {"item_code", row.item_code},
      {"item_name", row.item_name},
      {"warehouse_name", row.warehouse_name},
      {"qty", qty_text(row.qty)},
      {"amount_cents", row.amount_cents},
  };
}

std::string qty_direction_label(int direction) {
  if (direction > 0) return "入库";
  if (direction < 0) return "出库";
  return "全部";
}


}  // namespace

const ReportRouteSpec kReportStockLedgerRoute{"/api/reports/stock-ledger", "stock.read"};

void register_report_stock_ledger_routes(httplib::Server& server, Services& services) {
  register_report_route(server, kReportStockLedgerRoute,
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     ReportFilter filter = parse_filter(req);
                     const ReportParams params(req);
                     const std::string flow = params.text("flow");
                     if (flow == "in") filter.qty_direction = 1;
                     if (flow == "out") filter.qty_direction = -1;
                     if (params.has("biz_category")) {
                       filter.biz_category = params.text("biz_category");
                     }
                     const auto totals = services.reports.stock_ledger_totals(filter);
                     const auto settings = services.settings.load();
                     const std::string base_scope =
                         period_label(filter) + "；" +
                         dimension_label(filter.item_id, "商品") + "；" +
                         dimension_label(filter.warehouse_id, "仓库") + "；方向 " +
                         qty_direction_label(filter.qty_direction) + "；业务类型 " +
                         (filter.biz_category.empty() ? std::string("全部")
                                                      : biz_category_label(filter.biz_category)) +
                         "；成本口径 " + cost_basis_label(settings) + "；共 " +
                         std::to_string(totals.rows) + " 行";
                     // 导出不分页、不截断：边查边写，内存占用与总行数无关。
                     ReportFilter export_filter = filter;
                     export_filter.limit = 0;
                     export_filter.offset = 0;
                     const ReportView<LedgerDetailRow> export_view{
                         .title = "库存流水明细",
                         .scope = base_scope + "；全部导出",
                         .columns =
                             {
                                 text_column<LedgerDetailRow>("时间", "",
                                                              &LedgerDetailRow::biz_time),
                                 text_column<LedgerDetailRow>(
                                     "类型", "",
                                     [](const LedgerDetailRow& row) {
                                       return ledger_biz_label(row);
                                     }),
                                 text_column<LedgerDetailRow>(
                                     "业务类型", "",
                                     [](const LedgerDetailRow& row) {
                                       return biz_category_label(row.biz_category);
                                     }),
                                 text_column<LedgerDetailRow>("单据号", "",
                                                              &LedgerDetailRow::doc_no),
                                 text_column<LedgerDetailRow>("商品编码", "",
                                                              &LedgerDetailRow::item_code),
                                 text_column<LedgerDetailRow>("商品名称", "",
                                                              &LedgerDetailRow::item_name),
                                 text_column<LedgerDetailRow>("仓库", "",
                                                              &LedgerDetailRow::warehouse_name),
                                 text_column<LedgerDetailRow>(
                                     "数量", "",
                                     [](const LedgerDetailRow& row) {
                                       return qty_text(row.qty);
                                     }),
                                 money_column<LedgerDetailRow>("金额（元）", "",
                                                               &LedgerDetailRow::amount_cents),
                             },
                         .total = {TableCell::text_of("合计"),
                                   TableCell::text_of(""), TableCell::text_of(""),
                                   TableCell::text_of(""), TableCell::text_of(""),
                                   TableCell::text_of(""), TableCell::text_of(""),
                                   TableCell::text_of(qty_text(totals.qty)),
                                   TableCell::money_of(totals.amount_cents)},
                         .file_stem = "stock-ledger",
                     };
                     if (send_declared_stream<LedgerDetailRow>(
                             req, res, export_view,
                             [&services, export_filter](
                                 const std::function<bool(const LedgerDetailRow&)>& emit) {
                               return services.reports.stream_stock_ledger(export_filter, emit);
                             })) {
                       return;
                     }
                     const auto rows = services.reports.stock_ledger(filter);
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
                       list.push_back(ledger_to_json(row));
                     }
                     json_ok(res, nlohmann::json{{"total", totals.rows},
                                                 {"limit", filter.limit},
                                                 {"offset", filter.offset},
                                                 {"truncated", truncated},
                                                 {"cost_basis", settings.cost_basis},
                                                 {"cost_basis_changed_at",
                                                  settings.cost_basis_changed_at},
                                                 {"rows", list},
                                                 {"totals",
                                                  {{"qty", qty_text(totals.qty)},
                                                   {"amount_cents", totals.amount_cents}}}});
                   });


}

}  // namespace xiaotu
