#pragma once

// 声明式报表视图：标题、口径、列、合计行与文件名只声明一次，
// 同一份列映射同时供 CSV/XLSX 导出与 JSON 使用。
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

template <typename Row>
struct ReportView {
  std::string title;
  std::string scope;
  std::vector<std::string> header;
  TableRow total;
  std::string file_stem;
  // 表头之后、数据之前的特殊行（如期初余额），以及合计之后的附注行。
  std::vector<TableRow> prefix;
  std::vector<TableRow> footer;
  // bare 为 true 时导出不写抬头，用于沿用自定义格式的旧报表。
  bool bare = false;
  std::function<TableRow(const Row&)> to_table;
  std::function<nlohmann::json(const Row&)> to_json;
  // JSON 响应体为 {"rows": [...], "totals": {...}} 时提供；为空则直接返回行数组。
  std::function<nlohmann::json()> to_totals;
};

template <typename Row>
ReportTable table_of(const ReportView<Row>& view) {
  return ReportTable{
      .title = view.title,
      .scope = view.scope,
      .header = view.header,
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

// 一次性取全量行的报表：导出命中时写 CSV/XLSX，否则写 JSON。
template <typename Row>
void respond_declared(const httplib::Request& req, httplib::Response& res,
                      const ReportView<Row>& view, const std::vector<Row>& rows) {
  if (send_report_table<Row>(req, res, table_of(view), rows, view.to_table)) return;
  nlohmann::json list = rows_json(rows, view.to_json);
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
  return send_report_table_stream<Row>(req, res, table_of(view), produce, view.to_table);
}

}  // namespace report_common
}  // namespace xiaotu
