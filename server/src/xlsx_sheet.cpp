#include "xlsx_internal.h"

#include <cstdint>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace xiaotu {
using namespace xlsx_detail;

XlsxCell XlsxCell::text(std::string value) {
  XlsxCell cell;
  cell.kind = Kind::Text;
  cell.value = std::move(value);
  return cell;
}

XlsxCell XlsxCell::integer(std::int64_t value) {
  XlsxCell cell;
  cell.kind = Kind::Integer;
  cell.value = std::to_string(value);
  return cell;
}

XlsxCell XlsxCell::money(std::int64_t cents) {
  XlsxCell cell;
  cell.kind = Kind::Money;
  cell.value = cents_to_yuan(cents);
  return cell;
}

XlsxSheet::XlsxSheet(std::string name) : name_(sanitize_sheet_name(name)) {}

void XlsxSheet::add_text_row(std::initializer_list<std::string> cells) {
  std::vector<XlsxCell> row;
  row.reserve(cells.size());
  for (const auto& cell : cells) row.push_back(XlsxCell::text(cell));
  rows_.push_back(std::move(row));
  header_flags_.push_back(false);
}

void XlsxSheet::add_header_row(std::initializer_list<std::string> cells) {
  std::vector<XlsxCell> row;
  row.reserve(cells.size());
  for (const auto& cell : cells) row.push_back(XlsxCell::text(cell));
  rows_.push_back(std::move(row));
  header_flags_.push_back(true);
}

void XlsxSheet::add_row(std::initializer_list<XlsxCell> cells) {
  rows_.emplace_back(cells);
  header_flags_.push_back(false);
}

void XlsxSheet::add_text_row(const std::vector<std::string>& cells) {
  std::vector<XlsxCell> row;
  row.reserve(cells.size());
  for (const auto& cell : cells) row.push_back(XlsxCell::text(cell));
  rows_.push_back(std::move(row));
  header_flags_.push_back(false);
}

void XlsxSheet::add_header_row(const std::vector<std::string>& cells) {
  std::vector<XlsxCell> row;
  row.reserve(cells.size());
  for (const auto& cell : cells) row.push_back(XlsxCell::text(cell));
  rows_.push_back(std::move(row));
  header_flags_.push_back(true);
}

void XlsxSheet::add_row(const std::vector<XlsxCell>& cells) {
  rows_.push_back(cells);
  header_flags_.push_back(false);
}

std::string XlsxSheet::build() const {
  return zip_store({
      {"[Content_Types].xml", content_types_xml()},
      {"_rels/.rels", root_rels_xml()},
      {"xl/workbook.xml", workbook_xml(name_)},
      {"xl/_rels/workbook.xml.rels", workbook_rels_xml()},
      {"xl/styles.xml", styles_xml()},
      {"xl/worksheets/sheet1.xml", worksheet_xml(rows_, header_flags_)},
  });
}

}  // namespace xiaotu
