#include "print_render.h"

#include <cstdint>
#include <map>
#include <string>

#include "xiaotu/document.h"
#include "xiaotu/error.h"
#include "xiaotu/qty.h"
#include "xiaotu/services.h"

namespace xiaotu {
namespace {

struct PrintCatalog {
  std::map<std::int64_t, gen::ItemRow> items;
  std::map<std::int64_t, std::string> warehouses;
  std::string warehouse_name;
  std::string header_warehouse;
};

PrintCatalog load_print_catalog(Services& services, const DocDetail& detail) {
  PrintCatalog catalog;
  for (const auto& row : services.item.list()) catalog.items[row.id] = row;
  for (const auto& row : services.warehouse.list()) {
    catalog.warehouses[row.id] = row.name;
    if (row.id == detail.warehouse_id) catalog.warehouse_name = row.name;
  }
  return catalog;
}

nlohmann::json item_base_row(const DocLineInput& line, const PrintCatalog& catalog) {
  const auto found = catalog.items.find(line.item_id);
  return {{"item_code", found == catalog.items.end() ? std::string{} : found->second.code},
          {"item_name", found == catalog.items.end() ? std::string{} : found->second.name},
          {"spec", found == catalog.items.end() ? std::string{} : found->second.spec},
          {"unit", found == catalog.items.end() ? std::string{} : found->second.unit}};
}

nlohmann::json adjustment_row(const DocLineInput& line, const PrintCatalog& catalog, int line_no) {
  const auto wh = catalog.warehouses.find(line.warehouse_id);
  auto row = item_base_row(line, catalog);
  row.update({{"line_no", line_no},
              {"warehouse", wh == catalog.warehouses.end() ? std::string{} : wh->second},
              {"adjust_cents", line.adjust_cents},
              {"adjust_reason", line.adjust_reason}});
  return row;
}

nlohmann::json document_row(const DocLineInput& line, const PrintCatalog& catalog, int line_no) {
  auto row = item_base_row(line, catalog);
  row.update({{"line_no", line_no},
              {"qty", qty_text(line.qty)},
              {"price_cents", line.price_cents},
              {"amount_cents", mul_qty_price(line.qty, line.price_cents)},
              {"tax_rate_text", rate_text(line.tax_rate_bp)},
              {"price_includes_tax", line.price_includes_tax ? "是" : "否"},
              {"net_cents", line.net_cents},
              {"tax_cents", line.tax_cents},
              {"with_tax_cents", line.net_cents + line.tax_cents}});
  return row;
}

void render_document_lines(const DocDetail& detail, const PrintCatalog& catalog,
                           PrintRender& render) {
  int line_no = 0;
  for (const auto& line : detail.lines) {
    ++line_no;
    render.rows.push_back(detail.doc_type == "CST_ADJ"
                              ? adjustment_row(line, catalog, line_no)
                              : document_row(line, catalog, line_no));
  }
}

void render_document_header(const DocDetail& detail, PrintCatalog& catalog,
                            PrintRender& render) {
  catalog.header_warehouse = detail.doc_type == "CST_ADJ" ? "按明细行" : catalog.warehouse_name;
  const std::string status = doc_status_label(detail.status);
  render.subtitle = "单号 " + detail.doc_no + "；日期 " + detail.doc_date + "；仓库 " +
                    (catalog.header_warehouse.empty() ? "—" : catalog.header_warehouse) +
                    "；状态 " + status;
  render.header_fields = nlohmann::json::array({
      {{"label", "单号"}, {"value", detail.doc_no}},
      {{"label", "日期"}, {"value", detail.doc_date}},
      {{"label", "仓库"}, {"value", catalog.header_warehouse}},
      {{"label", "往来单位"}, {"value", detail.partner}},
  });
  if (!detail.biz_category.empty()) {
    render.header_fields.push_back(
        {{"label", "业务类型"}, {"value", stock_biz_category_label(detail.biz_category)}});
  }
  if (!detail.salesperson_name.empty()) {
    render.header_fields.push_back(
        {{"label", "业务员"}, {"value", detail.salesperson_name}});
  }
  render.header_fields.push_back({{"label", "状态"}, {"value", status}});
}

void render_document_totals(const DocDetail& detail, PrintRender& render) {
  render.totals = {{"total_qty", qty_text(detail.total_qty)},
                   {"total_amount_cents", detail.total_amount_cents},
                   {"total_amount_text", print_money_text(detail.total_amount_cents)},
                   {"total_net_cents", detail.total_net_cents},
                   {"total_tax_cents", detail.total_tax_cents},
                   {"total_with_tax_cents", detail.total_with_tax_cents},
                   {"total_net_text", print_money_text(detail.total_net_cents)},
                   {"total_tax_text", print_money_text(detail.total_tax_cents)},
                   {"total_with_tax_text", print_money_text(detail.total_with_tax_cents)}};
}

}  // namespace

void render_document(Services& services, const PrintTargetDef& target, const httplib::Request& req,
                     PrintRender& render) {
  const std::int64_t doc_id = param_i64(req, "doc_id", 0);
  if (doc_id <= 0) throw AppError("INVALID_INPUT", "请指定单据");
  const DocDetail detail = services.docs.detail(doc_id);
  if (detail.doc_type != target.key) {
    throw AppError("INVALID_INPUT",
                   "单据类型与打印目标不一致：" + detail.doc_type + " / " + target.key);
  }

  PrintCatalog catalog = load_print_catalog(services, detail);
  render_document_lines(detail, catalog, render);
  render_document_header(detail, catalog, render);
  render_document_totals(detail, render);
  render.placeholders["doc_no"] = detail.doc_no;
  render.placeholders["doc_date"] = detail.doc_date;
  render.placeholders["partner"] = detail.partner;
  render.placeholders["warehouse"] = catalog.warehouse_name;
}

}  // namespace xiaotu
