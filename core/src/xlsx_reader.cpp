#include "xiaotu/xlsx_reader.h"

#include <algorithm>
#include <cstddef>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "xiaotu/error.h"
#include "xlsx/xlsx_internal.h"

namespace xiaotu {

std::string trim_text(std::string_view value) {
  std::size_t start = 0;
  std::size_t end = value.size();
  while (start < end && xlsx_internal::is_space(value[start]))
    ++start;
  while (end > start && xlsx_internal::is_space(value[end - 1]))
    --end;
  return std::string(value.substr(start, end - start));
}

namespace {

using xlsx_internal::invalid;

void enforce_total_size(const xlsx_internal::ZipArchive& archive) {
  std::size_t total = 0;
  for (const auto& entry : archive.entries) {
    total += entry.uncompressed;
    if (total > xlsx_internal::kMaxTotalBytes) {
      invalid("xlsx 解压后体积过大，请拆分后再导入");
    }
  }
}

std::vector<std::string> read_header(std::vector<SheetRow>& rows) {
  auto header_row =
      std::find_if(rows.begin(), rows.end(), [](const SheetRow& row) { return row.number == 1; });
  if (header_row == rows.end())
    invalid("第 1 行必须是表头");

  std::vector<std::string> header = header_row->cells;
  for (std::string& cell : header)
    cell = trim_text(cell);
  while (!header.empty() && header.back().empty())
    header.pop_back();
  if (header.empty())
    invalid("第 1 行必须是表头，且不能为空");
  return header;
}

} // namespace

SheetTable read_first_sheet(std::string_view bytes) {
  xlsx_internal::ZipArchive archive{.bytes = bytes,
                                    .entries = xlsx_internal::read_central_directory(bytes)};
  const std::string sheet_path = xlsx_internal::resolve_first_sheet(archive);
  const xlsx_internal::ZipEntry* sheet = archive.find(sheet_path);
  if (sheet == nullptr)
    invalid("xlsx 中找不到工作表文件: " + sheet_path);
  enforce_total_size(archive);

  const std::string sheet_xml = archive.extract(*sheet);
  if (sheet_xml.find("<mergeCell") != std::string::npos ||
      sheet_xml.find("<mergeCells") != std::string::npos) {
    invalid("文件中存在合并单元格，请先取消合并再导入");
  }
  const auto shared = xlsx_internal::parse_shared_strings(archive);
  auto rows = xlsx_internal::parse_sheet_rows(sheet_xml, shared);

  SheetTable table{.header = read_header(rows)};
  for (SheetRow& row : rows) {
    if (row.number == 1)
      continue;
    if (row.cells.size() > table.header.size())
      table.header.resize(row.cells.size());
    table.rows.push_back(std::move(row));
  }
  return table;
}

std::size_t ColumnMap::index(std::string_view column) const {
  const auto it = index_.find(std::string(column));
  if (it == index_.end())
    invalid("表头缺少列「" + std::string(column) + "」");
  return it->second;
}

bool ColumnMap::has(std::string_view column) const {
  return index_.find(std::string(column)) != index_.end();
}

std::string ColumnMap::cell(const SheetRow& row, std::string_view column) const {
  const auto it = index_.find(std::string(column));
  if (it == index_.end() || it->second >= row.cells.size())
    return {};
  return trim_text(row.cells[it->second]);
}

namespace {

std::string available_columns(const std::vector<std::string>& known) {
  std::string available;
  for (const auto& item : known) {
    if (!available.empty())
      available += "、";
    available += item;
  }
  return available;
}

} // namespace

ColumnMap map_columns(const std::vector<std::string>& header, const std::vector<std::string>& known,
                      const std::vector<std::string>& required) {
  const std::set<std::string> allowed(known.begin(), known.end());
  ColumnMap map;
  for (std::size_t i = 0; i < header.size(); ++i) {
    const std::string& name = header[i];
    if (name.empty()) {
      invalid("表头第 " + xlsx_internal::column_letters(i) + " 列没有列名");
    }
    if (allowed.count(name) == 0) {
      invalid("表头「" + name + "」不是可导入的列；可用列：" + available_columns(known));
    }
    if (map.index_.count(name) > 0)
      invalid("表头「" + name + "」重复出现");
    map.index_[name] = i;
  }
  for (const auto& name : required) {
    if (map.index_.count(name) == 0)
      invalid("缺少必填列「" + name + "」");
  }
  return map;
}

} // namespace xiaotu
