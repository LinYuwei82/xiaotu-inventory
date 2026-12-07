#include "masterdata_routes_internal.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>

#include "xiaotu/csv.h"
#include "xiaotu/http_json.h"
#include "xiaotu/xlsx.h"

namespace xiaotu {

void csv_row(std::string& out, const std::vector<std::string>& fields) {
  bool first = true;
  for (const auto& field : fields) {
    if (!first) out += ',';
    first = false;
    out += csv_escape(field);
  }
  out += "\r\n";
}

void send_xlsx(httplib::Response& res, const std::string& filename, const std::string& body) {
  res.set_header("Content-Disposition", "attachment; filename=\"" + filename + "\"");
  res.set_content(body,
                  "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet");
}

void send_csv(httplib::Response& res, const std::string& filename, const std::string& body) {
  res.set_header("Content-Disposition", "attachment; filename=\"" + filename + "\"");
  res.set_content("\xEF\xBB\xBF" + body, "text/csv; charset=utf-8");
}

std::string date_stamp() {
  std::string stamp = now_text().substr(0, 10);
  stamp.erase(std::remove(stamp.begin(), stamp.end(), '-'), stamp.end());
  return stamp;
}

int hex_value(char ch) {
  if (ch >= '0' && ch <= '9') return ch - '0';
  if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
  if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
  return -1;
}

// 前端用 encodeURIComponent 传文件名，避免 HTTP 头里的非 ASCII 被改写。
std::string decode_percent(std::string_view value) {
  std::string out;
  out.reserve(value.size());
  for (std::size_t i = 0; i < value.size(); ++i) {
    if (value[i] == '%' && i + 2 < value.size()) {
      const int high = hex_value(value[i + 1]);
      const int low = hex_value(value[i + 2]);
      if (high >= 0 && low >= 0) {
        out.push_back(static_cast<char>(high * 16 + low));
        i += 2;
        continue;
      }
    }
    out.push_back(value[i]);
  }
  return out;
}

std::string import_filename(const httplib::Request& req) {
  std::string name = decode_percent(req.get_header_value("X-File-Name"));
  if (name.empty()) name = "import.xlsx";
  return name;
}

nlohmann::json issues_json(const std::vector<ImportIssue>& issues) {
  nlohmann::json list = nlohmann::json::array();
  for (const auto& issue : issues) {
    list.push_back(
        {{"row", issue.row}, {"column", issue.column}, {"reason", issue.reason}});
  }
  return list;
}

nlohmann::json import_json(const ImportReport& report) {
  if (!report.ok()) {
    nlohmann::json body;
    body["ok"] = false;
    body["code"] = "IMPORT_INVALID";
    body["message"] =
        "共 " + std::to_string(report.issues.size()) + " 行有问题，未导入任何数据";
    body["errors"] = issues_json(report.issues);
    return body;
  }
  nlohmann::json body;
  body["ok"] = true;
  body["inserted"] = report.outcome.inserted;
  body["updated"] = report.outcome.updated;
  body["backup"] = report.outcome.backup;
  return body;
}

std::string build_csv(const MasterExport& table) {
  std::string csv;
  csv_row(csv, table.header);
  for (const auto& row : table.rows) csv_row(csv, row);
  return csv;
}

std::string build_xlsx(const std::string& sheet_name, const MasterExport& table) {
  XlsxSheet sheet(sheet_name);
  sheet.add_header_row(table.header);
  for (const auto& row : table.rows) sheet.add_text_row(row);
  return sheet.build();
}

std::int64_t param_int(const httplib::Request& req, const char* name, std::int64_t fallback) {
  if (!req.has_param(name)) return fallback;
  try {
    return std::stoll(req.get_param_value(name));
  } catch (...) {
    return fallback;
  }
}

std::string like_pattern(const std::string& value) {
  // 用户输入里的 % 与 _ 按字面匹配，避免「%」把整表搜出来。
  std::string escaped;
  escaped.reserve(value.size() + 2);
  for (const char ch : value) {
    if (ch == '%' || ch == '_' || ch == '\\') escaped.push_back('\\');
    escaped.push_back(ch);
  }
  return "%" + escaped + "%";
}

nlohmann::json category_json(const ItemCategoryRow& row, const std::string& full_name) {
  return nlohmann::json{{"id", row.id},
                        {"parent_id", row.parent_id},
                        {"name", row.name},
                        {"full_name", full_name},
                        {"path", row.path},
                        {"sort_order", row.sort_order},
                        {"status", row.status},
                        {"depth", row.depth},
                        {"item_count", row.item_count}};
}

std::vector<std::string> category_names(const std::vector<ItemCategoryRow>& rows) {
  std::vector<std::string> names(rows.size());
  for (std::size_t i = 0; i < rows.size(); ++i) {
    names[i] = rows[i].name;
    std::string path = rows[i].path;
    // 去掉自己的 id，剩余前缀逐级找父分类。
    const std::size_t last = path.find_last_of('/', path.size() - 2);
    if (last == std::string::npos || last == 0) continue;
    path = path.substr(0, last + 1);
    for (std::size_t j = 0; j < rows.size(); ++j) {
      if (rows[j].path == path) {
        names[i] = names[j] + "/" + rows[i].name;
        break;
      }
    }
  }
  return names;
}

}  // namespace xiaotu
