#include "document_routes_internal.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "xiaotu/context.h"
#include "xiaotu/http_guard.h"
#include "xiaotu/http_json.h"
#include "xiaotu/http_util.h"
#include "xiaotu/permissions.h"
#include "xiaotu/services.h"
#include "xiaotu/xlsx.h"

namespace xiaotu {

using namespace document_route_detail;

namespace {

const std::vector<std::string>& document_export_header() {
  static const std::vector<std::string> header = {
      "行号", "商品编码", "商品名称", "规格", "单位", "数量",
      "单价（元）", "金额（录入价）", "税率", "含税", "净额（元）",
      "税额（元）", "价税合计（元）"};
  return header;
}

std::map<std::int64_t, gen::ItemRow> load_item_index(Services& services) {
  std::map<std::int64_t, gen::ItemRow> items;
  for (const auto& row : services.item.list()) items[row.id] = row;
  return items;
}

void write_document_export_xlsx(httplib::Response& res, const DocDetail& detail,
                                const std::map<std::int64_t, gen::ItemRow>& items) {
  XlsxSheet sheet(detail.doc_no);
  sheet.add_text_row({"单号", detail.doc_no});
  sheet.add_text_row({"日期", detail.doc_date});
  sheet.add_text_row({"往来单位", detail.partner});
  sheet.add_text_row({"备注", detail.remark});
  sheet.add_header_row(document_export_header());
  int line_no = 0;
  for (const auto& line : detail.lines) {
    const auto found = items.find(line.item_id);
    const bool missing = found == items.end();
    sheet.add_row(
        {XlsxCell::text(std::to_string(++line_no)),
         XlsxCell::text(missing ? "" : found->second.code),
         XlsxCell::text(missing ? "" : found->second.name),
         XlsxCell::text(missing ? "" : found->second.spec),
         XlsxCell::text(missing ? "" : found->second.unit),
         XlsxCell::text(qty_text(line.qty)),
         XlsxCell::money(line.price_cents),
         XlsxCell::money(mul_qty_price(line.qty, line.price_cents)),
         XlsxCell::text(rate_text(line.tax_rate_bp)),
         XlsxCell::text(line.price_includes_tax ? "是" : "否"),
         XlsxCell::money(line.net_cents),
         XlsxCell::money(line.tax_cents),
         XlsxCell::money(line.net_cents + line.tax_cents)});
  }
  sheet.add_row({XlsxCell::text("合计金额"), XlsxCell::text(""),
                 XlsxCell::text(""), XlsxCell::text(""),
                 XlsxCell::text(""), XlsxCell::text(""),
                 XlsxCell::text(""),
                 XlsxCell::money(detail.total_amount_cents),
                 XlsxCell::text(""), XlsxCell::text(""),
                 XlsxCell::money(detail.total_net_cents),
                 XlsxCell::money(detail.total_tax_cents),
                 XlsxCell::money(detail.total_with_tax_cents)});
  sheet.add_row({XlsxCell::text("税额"), XlsxCell::text(""),
                 XlsxCell::text(""), XlsxCell::text(""),
                 XlsxCell::text(""), XlsxCell::text(""),
                 XlsxCell::text(""), XlsxCell::text(""),
                 XlsxCell::text(""), XlsxCell::text(""),
                 XlsxCell::text(""),
                 XlsxCell::money(detail.total_tax_cents),
                 XlsxCell::text("")});
  sheet.add_row({XlsxCell::text("价税合计"), XlsxCell::text(""),
                 XlsxCell::text(""), XlsxCell::text(""),
                 XlsxCell::text(""), XlsxCell::text(""),
                 XlsxCell::text(""), XlsxCell::text(""),
                 XlsxCell::text(""), XlsxCell::text(""),
                 XlsxCell::text(""), XlsxCell::text(""),
                 XlsxCell::money(detail.total_with_tax_cents)});
  res.set_header("Content-Disposition",
                 "attachment; filename=\"" + detail.doc_no + ".xlsx\"");
  res.set_content(sheet.build(),
                  "application/vnd.openxmlformats-officedocument."
                  "spreadsheetml.sheet");
}

void write_document_export_csv(httplib::Response& res, const DocDetail& detail,
                               const std::map<std::int64_t, gen::ItemRow>& items) {
  std::string csv;
  append_csv_row(csv, {"单号", detail.doc_no});
  append_csv_row(csv, {"日期", detail.doc_date});
  append_csv_row(csv, {"往来单位", detail.partner});
  append_csv_row(csv, {"备注", detail.remark});
  append_csv_row(csv, {});
  append_csv_row(csv, document_export_header());
  int line_no = 0;
  for (const auto& line : detail.lines) {
    const auto found = items.find(line.item_id);
    const bool missing = found == items.end();
    append_csv_row(
        csv,
        {std::to_string(++line_no),
         missing ? "" : found->second.code,
         missing ? "" : found->second.name,
         missing ? "" : found->second.spec,
         missing ? "" : found->second.unit,
         qty_text(line.qty), export_yuan(line.price_cents),
         export_yuan(mul_qty_price(line.qty, line.price_cents)),
         rate_text(line.tax_rate_bp),
         line.price_includes_tax ? "是" : "否",
         export_yuan(line.net_cents), export_yuan(line.tax_cents),
         export_yuan(line.net_cents + line.tax_cents)});
  }
  append_csv_row(csv, {});
  append_csv_row(csv, {"合计金额", "", "", "", "", "", "",
                       export_yuan(detail.total_amount_cents), "", "",
                       export_yuan(detail.total_net_cents),
                       export_yuan(detail.total_tax_cents),
                       export_yuan(detail.total_with_tax_cents)});
  append_csv_row(csv, {"税额", "", "", "", "", "", "", "", "", "", "",
                       export_yuan(detail.total_tax_cents), ""});
  append_csv_row(csv, {"价税合计", "", "", "", "", "", "", "", "", "", "",
                       "", export_yuan(detail.total_with_tax_cents)});
  res.set_header("Content-Disposition",
                 "attachment; filename=\"" + detail.doc_no + ".csv\"");
  res.set_content("\xEF\xBB\xBF" + csv, "text/csv; charset=utf-8");
}

}  // namespace

void register_document_query_routes_0(httplib::Server& server, Services& services) {
  server.Get("/api/documents",
             guard("document.read",
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     const std::string doc_type = req.has_param("doc_type")
                                                      ? req.get_param_value("doc_type")
                                                      : "SAL_OUT";
                     if (!has_list_filter(req)) {
                       // 兼容分支：没有任何筛选参数时保持原来的数组响应。
                       nlohmann::json list = nlohmann::json::array();
                       for (const auto& summary : services.docs.list(doc_type)) {
                         list.push_back(summary_to_json(summary));
                       }
                       json_ok(res, list);
                       return;
                     }
                     DocListQuery query = build_list_query(req, doc_type);
                     const DocListPage page = services.docs.list_page(query);
                     nlohmann::json rows = nlohmann::json::array();
                     for (const auto& summary : page.rows) {
                       rows.push_back(summary_to_json(summary));
                     }
                     json_ok(res, nlohmann::json{{"rows", rows},
                                                 {"total_count", page.total_count},
                                                 {"total_amount_cents", page.total_amount_cents},
                                                 {"page", page.page},
                                                 {"page_size", page.page_size}});
                   }));
}

void register_document_query_routes_1(httplib::Server& server, Services& services) {
  server.Get("/api/documents/page",
             guard("document.read",
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     const std::string doc_type = req.has_param("doc_type")
                                                      ? req.get_param_value("doc_type")
                                                      : "SAL_OUT";
                     const DocListQuery query = build_list_query(req, doc_type);
                     const DocListPage page = services.docs.list_page(query);
                     nlohmann::json rows = nlohmann::json::array();
                     for (const auto& summary : page.rows) {
                       rows.push_back(summary_to_json(summary));
                     }
                     json_ok(res, nlohmann::json{{"rows", rows},
                                                 {"total_count", page.total_count},
                                                 {"total_amount_cents", page.total_amount_cents},
                                                 {"page", page.page},
                                                 {"page_size", page.page_size}});
                   }));
}

void register_document_query_routes_2(httplib::Server& server, Services& services) {
  server.Get(R"(/api/documents/(\d+))",
             guard("document.read",
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     const auto id = parse_id(req.matches[1].str());
                     json_ok(res, detail_to_json(services.docs.detail(id)));
                   }));
}

void register_document_query_routes_3(httplib::Server& server, Services& services) {
  server.Get(R"(/api/documents/(\d+)/export)",
             guard("document.read",
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     const std::int64_t id = parse_id(req.matches[1].str());
                     const DocDetail detail = services.docs.detail(id);
                     const auto items = load_item_index(services);
                     if (req.has_param("format") && req.get_param_value("format") == "xlsx") {
                       write_document_export_xlsx(res, detail, items);
                       return;
                     }
                     write_document_export_csv(res, detail, items);
                   }));
}

void register_document_query_routes(httplib::Server& server, Services& services) {
  register_document_query_routes_0(server, services);
  register_document_query_routes_1(server, services);
  register_document_query_routes_2(server, services);
  register_document_query_routes_3(server, services);
}

}  // namespace xiaotu
