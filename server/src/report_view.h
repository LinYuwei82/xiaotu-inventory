#pragma once

// 声明式报表视图：标题、口径、列、合计行与文件名只声明一次，
// 同一份列声明同时供 CSV/XLSX 导出与 JSON 使用。
// 只收敛「同一份报表定义在导出与 JSON 两处重复」的骨架，不接管各报表
// 不同的参数解析、取数与合计口径。

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "report_table.h"

namespace xiaotu {
namespace report_common {

// 列声明的唯一来源：header/cell 供 CSV/XLSX，json_key/json 供 JSON。
// header 为空的列只出现在 JSON，json_key 为空的列只出现在导出。
template <typename Row>
struct ReportColumn {
  std::string header;
  std::function<TableCell(const Row&)> cell;
  std::string json_key;
  // 为空时按 cell 类型回退：Text→字符串、Integer→整数、Money→整数分。
  std::function<nlohmann::json(const Row&)> json;
};

// 文本列：导出写文本，JSON 回退为同值字符串。
template <typename Row, typename Getter>
ReportColumn<Row> text_column(std::string header, std::string json_key, Getter get) {
  return ReportColumn<Row>{
      .header = std::move(header),
      .cell = [get](const Row& row) { return TableCell::text_of(std::invoke(get, row)); },
      .json_key = std::move(json_key),
  };
}

// 金额列：导出按「元」文本 / 数值单元格，JSON 回退为整数分。
template <typename Row, typename Getter>
ReportColumn<Row> money_column(std::string header, std::string json_key, Getter get) {
  return ReportColumn<Row>{
      .header = std::move(header),
      .cell = [get](const Row& row) { return TableCell::money_of(std::invoke(get, row)); },
      .json_key = std::move(json_key),
  };
}

// 整数列：导出写整数，JSON 回退为整数。
template <typename Row, typename Getter>
ReportColumn<Row> integer_column(std::string header, std::string json_key, Getter get) {
  return ReportColumn<Row>{
      .header = std::move(header),
      .cell = [get](const Row& row) { return TableCell::integer_of(std::invoke(get, row)); },
      .json_key = std::move(json_key),
  };
}

// 仅 JSON 列（如 id、has_inbound），不参与导出。
template <typename Row, typename Getter>
ReportColumn<Row> json_column(std::string json_key, Getter get) {
  return ReportColumn<Row>{
      .json_key = std::move(json_key),
      .json = [get](const Row& row) { return nlohmann::json(std::invoke(get, row)); },
  };
}

// 由列声明派生导出表头：只取有 header 的列。
template <typename Row>
std::vector<std::string> table_header(const std::vector<ReportColumn<Row>>& columns) {
  std::vector<std::string> header;
  header.reserve(columns.size());
  for (const ReportColumn<Row>& column : columns) {
    if (!column.header.empty()) header.push_back(column.header);
  }
  return header;
}

// 由列声明派生一行导出单元格：只取有 header 的列。
template <typename Row>
TableRow table_cells(const std::vector<ReportColumn<Row>>& columns, const Row& row) {
  TableRow cells;
  cells.reserve(columns.size());
  for (const ReportColumn<Row>& column : columns) {
    if (!column.header.empty() && column.cell) cells.push_back(column.cell(row));
  }
  return cells;
}

// 由列声明派生一行 JSON：只取有 json_key 的列。
template <typename Row>
nlohmann::json row_json(const std::vector<ReportColumn<Row>>& columns, const Row& row) {
  nlohmann::json object = nlohmann::json::object();
  for (const ReportColumn<Row>& column : columns) {
    if (column.json_key.empty()) continue;
    if (column.json) {
      object[column.json_key] = column.json(row);
      continue;
    }
    const TableCell cell = column.cell(row);
    switch (cell.kind) {
      case TableCell::Kind::Integer:
      case TableCell::Kind::Money:
        object[column.json_key] = cell.number;
        break;
      case TableCell::Kind::Text:
        object[column.json_key] = cell.text;
        break;
    }
  }
  return object;
}

template <typename Row>
struct ReportView {
  std::string title;
  std::string scope;
  std::vector<ReportColumn<Row>> columns;
  TableRow total;
  std::string file_stem;
  // 表头之后、数据之前的特殊行（如期初余额），以及合计之后的附注行。
  std::vector<TableRow> prefix;
  std::vector<TableRow> footer;
  // bare 为 true 时导出不写抬头，用于沿用自定义格式的旧报表。
  bool bare = false;
  // JSON 响应体为 {"rows": [...], "totals": {...}} 时提供；为空则直接返回行数组。
  std::function<nlohmann::json()> to_totals;
};

template <typename Row>
ReportTable table_of(const ReportView<Row>& view) {
  return ReportTable{
      .title = view.title,
      .scope = view.scope,
      .header = table_header(view.columns),
      .total = view.total,
      .file_stem = view.file_stem,
      .prefix = view.prefix,
      .footer = view.footer,
      .bare = view.bare,
  };
}

template <typename Row, typename Mapper>
nlohmann::json rows_json(const std::vector<Row>& rows, Mapper mapper) {
  nlohmann::json list = nlohmann::json::array();
  for (const Row& row : rows) {
    list.push_back(mapper(row));
  }
  return list;
}

// 只接管导出分支，JSON 由路由自行组装（导出格式需要复用、JSON 带额外字段的报表）。
template <typename Row>
bool send_declared_table(const httplib::Request& req, httplib::Response& res,
                         const ReportView<Row>& view, const std::vector<Row>& rows) {
  return send_report_table<Row>(
      req, res, table_of(view), rows,
      [columns = view.columns](const Row& row) { return table_cells(columns, row); });
}

// 一次性取全量行的报表：导出命中时写 CSV/XLSX，否则写 JSON。
template <typename Row>
void respond_declared(const httplib::Request& req, httplib::Response& res,
                      const ReportView<Row>& view, const std::vector<Row>& rows) {
  if (send_declared_table(req, res, view, rows)) return;
  nlohmann::json list = nlohmann::json::array();
  for (const Row& row : rows) {
    list.push_back(row_json(view.columns, row));
  }
  if (view.to_totals) {
    json_ok(res, nlohmann::json{{"rows", std::move(list)}, {"totals", view.to_totals()}});
  } else {
    json_ok(res, std::move(list));
  }
}

// 流式导出的明细报表：只接管导出分支；JSON 分页与 totals 由路由自行组装。
template <typename Row>
bool send_declared_stream(
    const httplib::Request& req, httplib::Response& res, const ReportView<Row>& view,
    const std::function<bool(const std::function<bool(const Row&)>&)>& produce) {
  return send_report_table_stream<Row>(
      req, res, table_of(view), produce,
      [columns = view.columns](const Row& row) { return table_cells(columns, row); });
}

}  // namespace report_common
}  // namespace xiaotu
