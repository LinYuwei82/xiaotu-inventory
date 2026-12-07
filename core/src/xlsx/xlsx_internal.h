#pragma once

// XLSX 读取器内部共享声明。ZIP 解压实现单独包含 miniz，避免第三方宏扩散。

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "xiaotu/xlsx_reader.h"

namespace xiaotu::xlsx_internal {

inline constexpr std::size_t kMaxEntryBytes = 64U << 20U;
inline constexpr std::size_t kMaxTotalBytes = 128U << 20U;

[[noreturn]] void invalid(const std::string& message);
bool is_space(char ch);

struct ZipEntry {
  std::string name;
  std::uint16_t flags = 0;
  std::uint16_t method = 0;
  std::uint32_t compressed = 0;
  std::uint32_t uncompressed = 0;
  std::uint32_t local_offset = 0;
};

struct ZipArchive {
  std::string_view bytes;
  std::vector<ZipEntry> entries;

  const ZipEntry* find(std::string_view name) const;
  std::string extract(const ZipEntry& entry) const;
};

std::vector<ZipEntry> read_central_directory(std::string_view bytes);

std::size_t find_open_tag(std::string_view xml, std::size_t from, std::string_view name);
std::size_t tag_end(std::string_view xml, std::size_t open);
std::string attribute(std::string_view tag, std::string_view name);
std::string xml_unescape(std::string_view value);
std::string collect_text(std::string_view xml);
std::vector<std::string> parse_shared_strings(const ZipArchive& archive);

std::string resolve_first_sheet(const ZipArchive& archive);
int column_index(std::string_view reference);
std::string column_letters(std::size_t index);

struct ParsedCell {
  std::size_t column = 0;
  std::string value;
};

std::vector<ParsedCell> parse_row_cells(std::string_view xml,
                                        const std::vector<std::string>& shared);
std::vector<SheetRow> parse_sheet_rows(const std::string& xml,
                                       const std::vector<std::string>& shared);

} // namespace xiaotu::xlsx_internal
