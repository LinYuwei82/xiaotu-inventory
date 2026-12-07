#include "xlsx_internal.h"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "xiaotu/error.h"

namespace xiaotu::xlsx_internal {
namespace {

int read_row_number(std::string_view tag, int last_number) {
  const std::string reference = attribute(tag, "r");
  if (reference.empty())
    return last_number + 1;
  try {
    return std::stoi(reference);
  } catch (const std::exception&) {
    return last_number + 1;
  }
}

bool has_text(const std::vector<ParsedCell>& cells) {
  for (const ParsedCell& cell : cells) {
    if (!trim_text(cell.value).empty())
      return true;
  }
  return false;
}

SheetRow materialize_row(int number, const std::vector<ParsedCell>& cells) {
  std::size_t width = 0;
  for (const ParsedCell& cell : cells)
    width = std::max(width, cell.column + 1);
  SheetRow row;
  row.number = number;
  row.cells.assign(width, std::string{});
  for (const ParsedCell& cell : cells)
    row.cells[cell.column] = cell.value;
  return row;
}

struct RowSpan {
  std::size_t tag_end = 0;
  std::size_t close = 0;
};

bool find_row_span(const std::string& xml, std::size_t open, std::size_t data_end, RowSpan& span) {
  span.tag_end = tag_end(xml, open);
  if (span.tag_end == std::string_view::npos || span.tag_end >= data_end)
    return false;
  if (xml[span.tag_end - 1] == '/')
    return true;
  span.close = xml.find("</row>", span.tag_end + 1);
  return span.close != std::string::npos && span.close <= data_end;
}

} // namespace

std::vector<SheetRow> parse_sheet_rows(const std::string& xml,
                                       const std::vector<std::string>& shared) {
  const std::size_t data_open = xml.find("<sheetData");
  if (data_open == std::string::npos)
    invalid("xlsx 的工作表缺少 sheetData");
  const std::size_t data_start = xml.find('>', data_open);
  const std::size_t data_end = xml.find("</sheetData>", data_start);
  if (data_start == std::string::npos || data_end == std::string::npos) {
    invalid("xlsx 的工作表损坏");
  }

  std::vector<SheetRow> rows;
  std::size_t position = data_start + 1;
  int last_number = 0;
  while (position < data_end) {
    const std::size_t open = find_open_tag(xml, position, "row");
    if (open == std::string::npos || open >= data_end)
      break;
    RowSpan span;
    if (!find_row_span(xml, open, data_end, span))
      break;

    const std::string_view tag = std::string_view(xml).substr(open, span.tag_end - open + 1);
    const int number = read_row_number(tag, last_number);
    last_number = number;
    std::vector<ParsedCell> cells;
    if (xml[span.tag_end - 1] != '/') {
      cells = parse_row_cells(
          std::string_view(xml).substr(span.tag_end + 1, span.close - span.tag_end - 1), shared);
      position = span.close + 6;
    } else {
      position = span.tag_end + 1;
    }
    if (has_text(cells))
      rows.push_back(materialize_row(number, cells));
  }
  return rows;
}

} // namespace xiaotu::xlsx_internal
