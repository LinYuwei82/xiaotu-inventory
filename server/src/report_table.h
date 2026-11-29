#pragma once

// 报表导出表格描述：表头 + 行映射只写一份，CSV 与 XLSX 由同一份数据生成。
// 金额单元格统一存整数分，CSV 换算成「元」文本，XLSX 写成数值单元格。

#include <httplib.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "report_common.h"
#include "xiaotu/export_gate.h"
#include "xiaotu/http_json.h"
#include "xiaotu/xlsx.h"

namespace xiaotu {
namespace report_common {

struct TableCell {
  enum class Kind { Text, Integer, Money };

  std::string text;
  std::int64_t number = 0;
  Kind kind = Kind::Text;

  static TableCell text_of(std::string value) {
    TableCell cell;
    cell.text = std::move(value);
    return cell;
  }

  static TableCell integer_of(std::int64_t value) {
    TableCell cell;
    cell.number = value;
    cell.kind = Kind::Integer;
    return cell;
  }

  static TableCell money_of(std::int64_t cents) {
    TableCell cell;
    cell.number = cents;
    cell.kind = Kind::Money;
    return cell;
  }
};

inline std::string cell_text(const TableCell& cell) {
  switch (cell.kind) {
    case TableCell::Kind::Integer:
      return std::to_string(cell.number);
    case TableCell::Kind::Money:
      return yuan(cell.number);
    case TableCell::Kind::Text:
      break;
  }
  return cell.text;
}

inline XlsxCell cell_xlsx(const TableCell& cell) {
  switch (cell.kind) {
    case TableCell::Kind::Integer:
      return XlsxCell::integer(cell.number);
    case TableCell::Kind::Money:
      return XlsxCell::money(cell.number);
    case TableCell::Kind::Text:
      break;
  }
  return XlsxCell::text(cell.text);
}

using TableRow = std::vector<TableCell>;

// 一张可导出的报表：file_stem 不含日期与扩展名；total 为空表示不输出合计行。
struct ReportTable {
  std::string title;
  std::string scope;
  std::vector<std::string> header;
  TableRow total;
  std::string file_stem;
  // prefix 在表头之后、数据之前（如期初余额）；footer 在合计之后（如撤销/核销附注）。
  std::vector<TableRow> prefix;
  std::vector<TableRow> footer;
  // bare：不输出「报表/筛选条件/导出时间/金额说明」抬头，供自定义格式导出复用。
  bool bare = false;
};

inline std::vector<std::string> csv_cells(const TableRow& row) {
  std::vector<std::string> cells;
  cells.reserve(row.size());
  for (const TableCell& cell : row) {
    cells.push_back(cell_text(cell));
  }
  return cells;
}

inline std::vector<XlsxCell> xlsx_cells(const TableRow& row) {
  std::vector<XlsxCell> cells;
  cells.reserve(row.size());
  for (const TableCell& cell : row) {
    cells.push_back(cell_xlsx(cell));
  }
  return cells;
}

// 一次性把内存里的行写成 CSV/XLSX；非导出请求返回 false，由调用方继续走 JSON。
template <typename Row>
bool send_report_table(const httplib::Request& req, httplib::Response& res,
                       const ReportTable& table, const std::vector<Row>& rows,
                       const std::function<TableRow(const Row&)>& map_row) {
  const bool want_csv = csv_requested(req);
  const bool want_xlsx = xlsx_requested(req);
  if (!want_csv && !want_xlsx) return false;
  // 整段导出（序列化 + 内容交付）共用同一个并发槽位，超限抛 EXPORT_BUSY。
  // 请求入口已占槽时直接复用，重查询不会再发生在拿槽位之前。
  auto lease = ensure_report_export_lease();
  if (want_csv) {
    std::string csv;
    if (!table.bare) {
      csv_preamble(csv, table.title, table.scope);
    }
    csv_row(csv, table.header);
    for (const TableRow& row : table.prefix) {
      csv_row(csv, csv_cells(row));
    }
    for (const Row& row : rows) {
      csv_row(csv, csv_cells(map_row(row)));
    }
    if (!table.total.empty()) {
      csv_row(csv, csv_cells(table.total));
    }
    for (const TableRow& row : table.footer) {
      csv_row(csv, csv_cells(row));
    }
    send_csv(res, table.file_stem + "-" + date_stamp() + ".csv", csv, lease);
    return true;
  }
  if (want_xlsx) {
    XlsxSheet sheet(table.title);
    if (!table.bare) {
      xlsx_preamble(sheet, table.title, table.scope);
    }
    sheet.add_header_row(table.header);
    for (const TableRow& row : table.prefix) {
      sheet.add_row(xlsx_cells(row));
    }
    for (const Row& row : rows) {
      sheet.add_row(xlsx_cells(map_row(row)));
    }
    if (!table.total.empty()) {
      sheet.add_row(xlsx_cells(table.total));
    }
    for (const TableRow& row : table.footer) {
      sheet.add_row(xlsx_cells(row));
    }
    send_xlsx(res, table.file_stem + "-" + date_stamp() + ".xlsx", sheet.build(), lease);
    return true;
  }
  return false;
}

// 流式版本：produce 把业务行逐条交给 emit（返回 false 表示写出失败），
// 内存占用与总行数无关；非导出请求返回 false。
// JSON 列表端点的统一骨架：先尝试导出，未命中再把行逐条映射成 JSON 数组。
// 这里只收敛「导出分支 → 循环 → json_ok」的重复，不做跨端点的服务/权限注册表，
// 避免为了抽象而重新拼装各报表不同的过滤与合计逻辑。
template <typename Row>
void respond_report_rows(const httplib::Request& req, httplib::Response& res,
                         const ReportTable& table, const std::vector<Row>& rows,
                         const std::function<TableRow(const Row&)>& to_table,
                         const std::function<nlohmann::json(const Row&)>& to_json) {
  if (send_report_table(req, res, table, rows, to_table)) return;
  nlohmann::json list = nlohmann::json::array();
  for (const Row& row : rows) {
    list.push_back(to_json(row));
  }
  json_ok(res, list);
}

template <typename Row>
bool send_report_table_stream(
    const httplib::Request& req, httplib::Response& res, const ReportTable& table,
    const std::function<bool(const std::function<bool(const Row&)>&)>& produce,
    const std::function<TableRow(const Row&)>& map_row) {
  const bool want_csv = csv_requested(req);
  const bool want_xlsx = xlsx_requested(req);
  if (!want_csv && !want_xlsx) return false;
  // 槽位覆盖「逐行取数 + 写出」整段；CSV 由 provider 持有到响应结束。
  auto lease = ensure_report_export_lease();
  if (want_csv) {
    // provider 在路由处理器返回后才触发，必须按值捕获，否则引用会悬空。
    send_csv_stream(
        res, table.file_stem + "-" + date_stamp() + ".csv",
        [table, produce, map_row](httplib::DataSink& sink, CsvStream& out) {
          if (!table.bare) {
            std::string preamble;
            csv_preamble(preamble, table.title, table.scope);
            if (!out.raw(sink, preamble)) return false;
          }
          if (!out.row(sink, table.header)) return false;
          for (const TableRow& row : table.prefix) {
            if (!out.row(sink, csv_cells(row))) return false;
          }
          const bool streamed = produce([&](const Row& row) {
            return out.row(sink, csv_cells(map_row(row)));
          });
          if (!streamed) return false;
          if (!table.total.empty() && !out.row(sink, csv_cells(table.total))) return false;
          for (const TableRow& row : table.footer) {
            if (!out.row(sink, csv_cells(row))) return false;
          }
          return true;
        },
        lease);
    return true;
  }
  if (want_xlsx) {
    XlsxStreamWriter sheet(table.title);
    if (!table.bare) {
      xlsx_preamble(sheet, table.title, table.scope);
    }
    sheet.add_header_row(table.header);
    for (const TableRow& row : table.prefix) {
      sheet.add_row(xlsx_cells(row));
    }
    const bool streamed = produce([&](const Row& row) {
      sheet.add_row(xlsx_cells(map_row(row)));
      return sheet.ok();
    });
    if (streamed && !table.total.empty()) {
      sheet.add_row(xlsx_cells(table.total));
    }
    if (streamed) {
      for (const TableRow& row : table.footer) {
        sheet.add_row(xlsx_cells(row));
      }
    }
    const std::string path = sheet.finish();
    if (path.empty()) {
      json_error(res, 500, "EXPORT_FAILED", "导出文件生成失败");
      return true;
    }
    send_xlsx_file(res, table.file_stem + "-" + date_stamp() + ".xlsx", path, lease);
    return true;
  }
  return false;
}

}  // namespace report_common
}  // namespace xiaotu
