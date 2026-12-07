#include "xlsx_internal.h"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace xiaotu {
using namespace xlsx_detail;

XlsxStreamWriter::XlsxStreamWriter(std::string name) : name_(sanitize_sheet_name(name)) {
  try {
    sheet_path_ = temp_path(".sheet");
  } catch (const std::exception&) {
    ok_ = false;
    return;
  }
  sheet_.open(sheet_path_, std::ios::binary | std::ios::trunc);
  if (!sheet_.is_open()) {
    ok_ = false;
    return;
  }
  ok_ = true;
  append_raw(kSheetPrefix);
}

XlsxStreamWriter::~XlsxStreamWriter() {
  if (sheet_.is_open()) sheet_.close();
  if (!sheet_path_.empty()) {
    std::error_code error;
    std::filesystem::remove(sheet_path_, error);
  }
}

void XlsxStreamWriter::append_raw(const std::string& text) {
  if (!ok_) return;
  pending_ += text;
  if (pending_.size() >= 64 * 1024) flush_pending();
}

void XlsxStreamWriter::flush_pending() {
  if (pending_.empty()) return;
  if (!ok_) {
    pending_.clear();
    return;
  }
  crc_ = crc32_update(crc_, pending_.data(), pending_.size());
  sheet_size_ += pending_.size();
  sheet_.write(pending_.data(), static_cast<std::streamsize>(pending_.size()));
  pending_.clear();
  if (!sheet_) ok_ = false;
}

void XlsxStreamWriter::append_row(const std::vector<XlsxCell>& cells, bool header) {
  if (!ok_) return;
  append_raw(row_xml(static_cast<std::size_t>(row_count_), cells, header));
  ++row_count_;
}

void XlsxStreamWriter::add_text_row(std::initializer_list<std::string> cells) {
  add_text_row(std::vector<std::string>(cells));
}

void XlsxStreamWriter::add_header_row(std::initializer_list<std::string> cells) {
  add_header_row(std::vector<std::string>(cells));
}

void XlsxStreamWriter::add_row(std::initializer_list<XlsxCell> cells) {
  add_row(std::vector<XlsxCell>(cells));
}

void XlsxStreamWriter::add_text_row(const std::vector<std::string>& cells) {
  std::vector<XlsxCell> row;
  row.reserve(cells.size());
  for (const auto& cell : cells) row.push_back(XlsxCell::text(cell));
  append_row(row, false);
}

void XlsxStreamWriter::add_header_row(const std::vector<std::string>& cells) {
  std::vector<XlsxCell> row;
  row.reserve(cells.size());
  for (const auto& cell : cells) row.push_back(XlsxCell::text(cell));
  append_row(row, true);
}

void XlsxStreamWriter::add_row(const std::vector<XlsxCell>& cells) { append_row(cells, false); }

namespace {

struct ZipEntry {
  std::string name;
  std::uint32_t crc = 0;
  std::uint32_t size = 0;
  std::uint32_t offset = 0;
};

std::uint32_t stream_offset(std::ofstream& out) {
  return static_cast<std::uint32_t>(out.tellp());
}

void write_memory_part(std::ofstream& out, std::vector<ZipEntry>& central,
                       const std::string& part, const std::string& data) {
  const std::uint32_t crc = crc32(data);
  const std::uint32_t size = static_cast<std::uint32_t>(data.size());
  central.push_back(ZipEntry{part, crc, size, stream_offset(out)});
  write_local_header(out, part, crc, size);
  out.write(data.data(), static_cast<std::streamsize>(data.size()));
}

bool copy_sheet_part(std::ofstream& out, const std::string& sheet_path, std::uint32_t bytes) {
  std::ifstream in(sheet_path, std::ios::binary);
  const bool copied = in.is_open() && copy_stream(in, out, bytes);
  in.close();
  return copied;
}

// 按 ZIP 中「本地头 + 数据 + 中央目录 + 结束记录」的固定顺序封包，
// 工作表数据直接从临时文件拷贝，保持流式写出。
bool write_archive(const std::string& output, const std::string& sheet_path,
                   const std::string& sheet_name, std::uint32_t sheet_bytes,
                   std::uint32_t sheet_crc) {
  std::ofstream out(output, std::ios::binary | std::ios::trunc);
  if (!out.is_open()) return false;

  std::vector<ZipEntry> central;
  write_memory_part(out, central, "[Content_Types].xml", content_types_xml());
  write_memory_part(out, central, "_rels/.rels", root_rels_xml());
  write_memory_part(out, central, "xl/workbook.xml", workbook_xml(sheet_name));
  write_memory_part(out, central, "xl/_rels/workbook.xml.rels", workbook_rels_xml());
  write_memory_part(out, central, "xl/styles.xml", styles_xml());

  const std::string sheet_part = "xl/worksheets/sheet1.xml";
  central.push_back(ZipEntry{sheet_part, sheet_crc, sheet_bytes, stream_offset(out)});
  write_local_header(out, sheet_part, sheet_crc, sheet_bytes);
  if (!copy_sheet_part(out, sheet_path, sheet_bytes)) {
    out.close();
    std::error_code error;
    std::filesystem::remove(output, error);
    return false;
  }

  const std::uint32_t central_offset = stream_offset(out);
  for (const auto& entry : central) {
    write_central_header(out, entry.name, entry.crc, entry.size, entry.offset);
  }
  const std::uint32_t central_size = stream_offset(out) - central_offset;
  write_u32(out, 0x06054b50u);
  write_u16(out, 0);
  write_u16(out, 0);
  write_u16(out, static_cast<std::uint16_t>(central.size()));
  write_u16(out, static_cast<std::uint16_t>(central.size()));
  write_u32(out, central_size);
  write_u32(out, central_offset);
  write_u16(out, 0);
  out.flush();
  const bool out_ok = static_cast<bool>(out);
  out.close();
  if (!out_ok) {
    std::error_code error;
    std::filesystem::remove(output, error);
    return false;
  }
  return true;
}

}  // namespace

std::string XlsxStreamWriter::finish() {
  if (!ok_) return {};
  append_raw(kSheetSuffix);
  flush_pending();
  sheet_.flush();
  const bool sheet_ok = static_cast<bool>(sheet_);
  sheet_.close();
  if (!sheet_ok || sheet_size_ > 0xFFFFFFFFull) {
    ok_ = false;
    return {};
  }

  std::string output;
  try {
    output = temp_path(".xlsx");
  } catch (const std::exception&) {
    ok_ = false;
    return {};
  }

  if (!write_archive(output, sheet_path_, name_, static_cast<std::uint32_t>(sheet_size_),
                     crc_ ^ 0xFFFFFFFFu)) {
    ok_ = false;
    return {};
  }

  std::error_code error;
  std::filesystem::remove(sheet_path_, error);
  sheet_path_.clear();
  ok_ = false;  // 已完成，防止重复调用再追加一次结尾标签
  return output;
}

}  // namespace xiaotu
