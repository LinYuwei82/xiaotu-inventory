#pragma once

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <string>
#include <utility>
#include <vector>

#include "xiaotu/xlsx.h"

namespace xiaotu::xlsx_detail {

std::uint32_t crc32_update(std::uint32_t state, const char* data, std::size_t size);
std::uint32_t crc32(const std::string& data);

std::string cents_to_yuan(std::int64_t cents);
std::string sanitize_sheet_name(const std::string& name);
std::string row_xml(std::size_t row_index, const std::vector<XlsxCell>& cells, bool header);
std::string worksheet_xml(const std::vector<std::vector<XlsxCell>>& rows,
                          const std::vector<bool>& header_flags);
std::string workbook_xml(const std::string& sheet_name);
std::string styles_xml();
std::string content_types_xml();
std::string root_rels_xml();
std::string workbook_rels_xml();

extern const char* const kSheetPrefix;
extern const char* const kSheetSuffix;

std::string zip_store(const std::vector<std::pair<std::string, std::string>>& files);
void write_u16(std::ostream& out, std::uint16_t value);
void write_u32(std::ostream& out, std::uint32_t value);
void write_local_header(std::ostream& out, const std::string& name, std::uint32_t crc,
                        std::uint32_t size);
void write_central_header(std::ostream& out, const std::string& name, std::uint32_t crc,
                          std::uint32_t size, std::uint32_t offset);
std::string temp_path(const char* suffix);
bool copy_stream(std::istream& in, std::ostream& out, std::uint64_t expected);

}  // namespace xiaotu::xlsx_detail
