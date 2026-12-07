#include "xlsx_internal.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "xiaotu/error.h"

namespace xiaotu::xlsx_internal {
namespace {

void resolve_shared_string(std::string& value, const std::vector<std::string>& shared) {
  if (value.empty())
    return;
  try {
    const std::size_t shared_index = static_cast<std::size_t>(std::stoull(value));
    if (shared_index >= shared.size())
      invalid("xlsx 的共享字符串索引越界");
    value = shared[shared_index];
  } catch (const std::exception&) {
    invalid("xlsx 的共享字符串索引无效");
  }
}

std::string read_cell_content(std::string_view content, const std::string& type,
                              const std::vector<std::string>& shared) {
  std::string value;
  if (type == "inlineStr") {
    const std::size_t is = content.find("<is");
    if (is != std::string_view::npos)
      value = collect_text(content.substr(is));
    return value;
  }

  const std::size_t v_open = find_open_tag(content, 0, "v");
  if (v_open != std::string_view::npos) {
    const std::size_t v_end = tag_end(content, v_open);
    if (v_end != std::string_view::npos && content[v_end - 1] != '/') {
      const std::size_t v_close = content.find("</v>", v_end + 1);
      if (v_close != std::string_view::npos) {
        value = xml_unescape(content.substr(v_end + 1, v_close - v_end - 1));
      }
    }
  }
  if (type == "s")
    resolve_shared_string(value, shared);
  return value;
}

} // namespace

std::vector<ParsedCell> parse_row_cells(std::string_view xml,
                                        const std::vector<std::string>& shared) {
  std::vector<ParsedCell> cells;
  std::size_t position = 0;
  std::size_t next_column = 0;
  while (true) {
    const std::size_t open = find_open_tag(xml, position, "c");
    if (open == std::string_view::npos)
      break;
    const std::size_t end_of_tag = tag_end(xml, open);
    if (end_of_tag == std::string_view::npos)
      break;
    const std::string_view tag = xml.substr(open, end_of_tag - open + 1);
    const std::string reference = attribute(tag, "r");
    const std::size_t column = reference.empty()
                                   ? next_column
                                   : static_cast<std::size_t>(std::max(0, column_index(reference)));
    const std::string type = attribute(tag, "t");

    std::string value;
    if (xml[end_of_tag - 1] != '/') {
      const std::size_t close = xml.find("</c>", end_of_tag + 1);
      if (close == std::string_view::npos)
        break;
      value = read_cell_content(xml.substr(end_of_tag + 1, close - end_of_tag - 1), type, shared);
      position = close + 4;
    } else {
      position = end_of_tag + 1;
    }
    cells.push_back(ParsedCell{column, std::move(value)});
    next_column = column + 1;
  }
  return cells;
}

} // namespace xiaotu::xlsx_internal
