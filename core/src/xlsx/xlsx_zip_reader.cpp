#include "xlsx_internal.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "miniz.h"
#include "xiaotu/error.h"

namespace xiaotu::xlsx_internal {
namespace {

std::uint16_t le16(const unsigned char* data) {
  return static_cast<std::uint16_t>(data[0] | (static_cast<std::uint16_t>(data[1]) << 8));
}

std::uint32_t le32(const unsigned char* data) {
  return static_cast<std::uint32_t>(data[0]) | (static_cast<std::uint32_t>(data[1]) << 8) |
         (static_cast<std::uint32_t>(data[2]) << 16) | (static_cast<std::uint32_t>(data[3]) << 24);
}

std::size_t find_end_of_central_directory(std::string_view bytes, const unsigned char* data) {
  if (bytes.size() < 22)
    invalid("文件不是有效的 xlsx（ZIP 过短）");
  const std::size_t min_offset = bytes.size() > 22 + 65535 ? bytes.size() - 22 - 65535 : 0;
  for (std::size_t i = bytes.size() - 22;; --i) {
    if (le32(data + i) == 0x06054b50u)
      return i;
    if (i == min_offset)
      break;
  }
  invalid("文件不是有效的 xlsx（找不到 ZIP 目录）");
}

ZipEntry read_directory_entry(std::string_view bytes, const unsigned char* data,
                              std::size_t position, std::size_t& next) {
  if (position + 46 > bytes.size() || le32(data + position) != 0x02014b50u) {
    invalid("xlsx 的 ZIP 目录损坏");
  }
  const std::uint16_t name_length = le16(data + position + 28);
  const std::uint16_t extra_length = le16(data + position + 30);
  const std::uint16_t comment_length = le16(data + position + 32);
  next = position + 46 + static_cast<std::size_t>(name_length) + extra_length + comment_length;
  if (next > bytes.size())
    invalid("xlsx 的 ZIP 目录损坏");

  ZipEntry entry;
  entry.flags = le16(data + position + 8);
  entry.method = le16(data + position + 10);
  entry.compressed = le32(data + position + 20);
  entry.uncompressed = le32(data + position + 24);
  entry.local_offset = le32(data + position + 42);
  entry.name.assign(bytes.substr(position + 46, name_length));
  return entry;
}

std::string extract_payload(const ZipEntry& entry, std::string_view compressed) {
  if (entry.method == 0) {
    if (compressed.size() != entry.uncompressed)
      invalid("xlsx 的 ZIP 数据长度不一致");
    return std::string(compressed);
  }
  if (entry.method != 8)
    invalid("xlsx 使用了不支持的压缩方式");
  if (entry.uncompressed == 0)
    return {};

  // ZIP 里的 deflate 是裸流（没有 zlib 头），用 tinfl 的内存接口解压。
  std::string output(entry.uncompressed, '\0');
  const std::size_t written = tinfl_decompress_mem_to_mem(
      reinterpret_cast<void*>(output.data()), output.size(),
      reinterpret_cast<const void*>(compressed.data()), compressed.size(), 0);
  if (written == TINFL_DECOMPRESS_MEM_TO_MEM_FAILED || written != output.size()) {
    invalid("xlsx 解压失败（文件可能已损坏）");
  }
  return output;
}

} // namespace

[[noreturn]] void invalid(const std::string& message) {
  throw AppError("IMPORT_INVALID", message);
}

const ZipEntry* ZipArchive::find(std::string_view name) const {
  for (const auto& entry : entries) {
    if (entry.name == name)
      return &entry;
  }
  return nullptr;
}

std::vector<ZipEntry> read_central_directory(std::string_view bytes) {
  const auto* data = reinterpret_cast<const unsigned char*>(bytes.data());
  const std::size_t eocd = find_end_of_central_directory(bytes, data);
  const std::uint16_t count = le16(data + eocd + 10);
  const std::uint32_t offset = le32(data + eocd + 16);
  if (count == 0xFFFFu || offset == 0xFFFFFFFFu)
    invalid("暂不支持 ZIP64 格式的 xlsx");
  if (offset > bytes.size())
    invalid("xlsx 的 ZIP 目录位置无效");

  std::vector<ZipEntry> entries;
  entries.reserve(count);
  std::size_t position = offset;
  for (std::uint16_t i = 0; i < count; ++i) {
    std::size_t next = 0;
    entries.push_back(read_directory_entry(bytes, data, position, next));
    position = next;
  }
  return entries;
}

std::string ZipArchive::extract(const ZipEntry& entry) const {
  const auto* data = reinterpret_cast<const unsigned char*>(bytes.data());
  if ((entry.flags & 0x0001u) != 0)
    invalid("xlsx 已加密，无法读取");
  // local_offset 来自文件内容（uint32），必须先转成 size_t 再参与比较，
  // 否则 0xFFFFFFFF + 30 会在 32 位无符号里回绕成 29，绕过边界检查后越界读。
  const std::size_t local_offset = static_cast<std::size_t>(entry.local_offset);
  if (bytes.size() < 30 || local_offset > bytes.size() - 30 ||
      le32(data + local_offset) != 0x04034b50u) {
    invalid("xlsx 的 ZIP 数据头损坏");
  }
  const std::uint16_t name_length = le16(data + local_offset + 26);
  const std::uint16_t extra_length = le16(data + local_offset + 28);
  const std::size_t start =
      local_offset + 30 + static_cast<std::size_t>(name_length) + extra_length;
  if (start + entry.compressed > bytes.size())
    invalid("xlsx 的 ZIP 数据越界");
  if (entry.uncompressed > kMaxEntryBytes)
    invalid("xlsx 内容过大，请拆分后再导入");
  return extract_payload(entry, bytes.substr(start, entry.compressed));
}

} // namespace xiaotu::xlsx_internal
