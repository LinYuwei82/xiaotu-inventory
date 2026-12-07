#include <cstdint>
#include <ostream>
#include <sstream>
#include <string>
#include <string_view>

#include "partner/partner_preview_internal.h"
#include "xiaotu/csv.h"
#include "xiaotu/money.h"

namespace xiaotu {
namespace {

using partner_preview_internal::json_escape;

std::string origin_label(std::string_view origin) {
  if (origin == "AUTO_ARCHIVE") return "自动补建";
  if (origin == "MANUAL") return "手工/合并";
  return origin.empty() ? "—" : std::string(origin);
}

std::string row_label(const PartnerPreviewRow& row) {
  std::ostringstream out;
  out << preview_side_label(row.side) << " " << (row.code.empty() ? "（无编号）" : row.code) << " "
      << row.name << " | 税号 " << (row.tax_no.empty() ? "—" : row.tax_no) << " | 电话 "
      << (row.phone.empty() ? "—" : row.phone) << " | 应收 " << format_cents(row.ar_open_cents)
      << " | 应付 " << format_cents(row.ap_open_cents) << " | 单据 " << row.ar_docs << "/"
      << row.ap_docs << " | 期初 " << row.opening_rows << " | 键 "
      << (row.partner_key.empty() ? "—" : row.partner_key) << " | 来源 "
      << origin_label(row.origin);
  return out.str();
}

void write_text_group(std::ostringstream& out, const PartnerPreviewGroup& group) {
  out << "\n[" << preview_match_label(group.match) << "] " << group.match_value
      << (group.keys_conflict ? "（存在多个 partner_key）" : "") << "\n";
  for (const auto& row : group.rows) out << "  " << row_label(row) << "\n";
}

void write_text_multi_key(std::ostringstream& out, const PartnerMultiKeyUnit& unit) {
  out << "  名称: " << unit.name << "（" << unit.keys.size() << " 个 key）\n";
  for (const auto& row : unit.keys) {
    out << "    " << preview_side_label(row.side) << " " << row.partner_key << " | 应收 "
        << format_cents(row.ar_open_cents) << " | 应付 " << format_cents(row.ap_open_cents)
        << " | 单据 " << row.ar_docs << "/" << row.ap_docs << " | 期初 " << row.opening_rows
        << "\n";
  }
}

void write_json_group_row(std::ostringstream& out, const PartnerPreviewRow& row) {
  out << "{\"side\":\"" << preview_side_label(row.side) << "\",\"code\":\""
      << json_escape(row.code) << "\",\"name\":\"" << json_escape(row.name) << "\",\"tax_no\":\""
      << json_escape(row.tax_no) << "\",\"phone\":\"" << json_escape(row.phone)
      << "\",\"ar_open_cents\":" << row.ar_open_cents << ",\"ap_open_cents\":"
      << row.ap_open_cents << ",\"ar_docs\":" << row.ar_docs << ",\"ap_docs\":" << row.ap_docs
      << ",\"opening_rows\":" << row.opening_rows << ",\"partner_key\":\""
      << json_escape(row.partner_key) << "\",\"origin\":\"" << json_escape(row.origin)
      << "\"}";
}

void write_json_group(std::ostringstream& out, const PartnerPreviewGroup& group,
                      bool first_group) {
  if (!first_group) out << ",";
  out << "{\"match\":\"" << preview_match_label(group.match) << "\",\"match_value\":\""
      << json_escape(group.match_value) << "\",\"keys_conflict\":"
      << (group.keys_conflict ? "true" : "false") << ",\"rows\":[";
  bool first_row = true;
  for (const auto& row : group.rows) {
    if (!first_row) out << ",";
    first_row = false;
    write_json_group_row(out, row);
  }
  out << "]}";
}

void write_json_key_row(std::ostringstream& out, const PartnerPreviewRow& row) {
  out << "{\"partner_key\":\"" << json_escape(row.partner_key) << "\",\"side\":\""
      << preview_side_label(row.side) << "\",\"ar_open_cents\":" << row.ar_open_cents
      << ",\"ap_open_cents\":" << row.ap_open_cents << ",\"ar_docs\":" << row.ar_docs
      << ",\"ap_docs\":" << row.ap_docs << ",\"opening_rows\":" << row.opening_rows
      << ",\"origin\":\"" << json_escape(row.origin) << "\"}";
}

void write_json_multi_key(std::ostringstream& out, const PartnerMultiKeyUnit& unit,
                          bool first_unit) {
  if (!first_unit) out << ",";
  out << "{\"name\":\"" << json_escape(unit.name) << "\",\"keys\":[";
  bool first_key = true;
  for (const auto& row : unit.keys) {
    if (!first_key) out << ",";
    first_key = false;
    write_json_key_row(out, row);
  }
  out << "]}";
}

void write_csv_row(std::ostringstream& out, std::string_view section, std::string_view match,
                   const PartnerPreviewRow& row) {
  out << section << "," << csv_escape(match) << "," << csv_escape(preview_side_label(row.side))
      << "," << csv_escape(row.code) << "," << csv_escape(row.name) << ","
      << csv_escape(row.tax_no) << "," << csv_escape(row.phone) << ","
      << format_cents(row.ar_open_cents) << "," << format_cents(row.ap_open_cents) << ","
      << row.ar_docs << "," << row.ap_docs << "," << row.opening_rows << ","
      << csv_escape(row.partner_key) << "," << csv_escape(row.origin) << "\n";
}

}  // namespace

namespace partner_preview_internal {

std::string json_escape(std::string_view text) {
  std::string out;
  out.reserve(text.size() + 8);
  for (const char ch : text) {
    switch (ch) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default: out.push_back(ch);
    }
  }
  return out;
}

}  // namespace partner_preview_internal

std::string partner_preview_text(const PartnerPreviewReport& report) {
  std::ostringstream out;
  out << "往来单位归并预览（只读，不写库）\n";
  out << "档案: 客户 " << report.customer_total << " 条，供应商 " << report.supplier_total
      << " 条；台账 key: " << report.ledger_key_total << " 个\n";
  out << "候选合并组: " << report.groups.size() << " 组，涉及档案 " << report.group_records
      << " 条；高置信 " << report.high_count << " 组，中高 " << report.medium_count
      << " 组，仅名称 " << report.name_only_count << " 组\n";
  if (report.groups.empty()) {
    out << "候选合并组: 0 组（现有档案中没有命中税号、名称+电话或同名规则的两条以上记录）\n";
  }
  for (const auto& group : report.groups) write_text_group(out, group);
  out << "\n同一单位存在多个 partner_key: " << report.multi_key_units.size() << " 个单位\n";
  for (const auto& unit : report.multi_key_units) write_text_multi_key(out, unit);
  return out.str();
}

std::string partner_preview_json(const PartnerPreviewReport& report) {
  std::ostringstream out;
  out << "{\"customer_total\":" << report.customer_total
      << ",\"supplier_total\":" << report.supplier_total
      << ",\"ledger_key_total\":" << report.ledger_key_total
      << ",\"groups\":" << report.groups.size()
      << ",\"group_records\":" << report.group_records
      << ",\"high\":" << report.high_count << ",\"medium\":" << report.medium_count
      << ",\"name_only\":" << report.name_only_count << ",\"multi_key_units\":"
      << report.multi_key_units.size() << ",\"candidates\":[";
  bool first_group = true;
  for (const auto& group : report.groups) {
    write_json_group(out, group, first_group);
    first_group = false;
  }
  out << "],\"multi_key\":[";
  bool first_unit = true;
  for (const auto& unit : report.multi_key_units) {
    write_json_multi_key(out, unit, first_unit);
    first_unit = false;
  }
  out << "]}\n";
  return out.str();
}

std::string partner_preview_csv(const PartnerPreviewReport& report) {
  std::ostringstream out;
  out << "section,match,side,code,name,tax_no,phone,ar_open,ap_open,ar_docs,ap_docs,opening_rows,"
         "partner_key,origin\n";
  for (const auto& group : report.groups) {
    for (const auto& row : group.rows) {
      write_csv_row(out, "group", preview_match_label(group.match), row);
    }
  }
  for (const auto& unit : report.multi_key_units) {
    for (const auto& row : unit.keys) write_csv_row(out, "multi_key", "multi_key", row);
  }
  return out.str();
}

}  // namespace xiaotu
