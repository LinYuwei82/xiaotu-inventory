#include "xlsx_internal.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

namespace xiaotu::xlsx_detail {

void put_u16(std::string& out, std::uint16_t value) {
  out.push_back(static_cast<char>(value & 0xFF));
  out.push_back(static_cast<char>((value >> 8) & 0xFF));
}

void put_u32(std::string& out, std::uint32_t value) {
  out.push_back(static_cast<char>(value & 0xFF));
  out.push_back(static_cast<char>((value >> 8) & 0xFF));
  out.push_back(static_cast<char>((value >> 16) & 0xFF));
  out.push_back(static_cast<char>((value >> 24) & 0xFF));
}

const std::array<std::uint32_t, 256>& crc_table() {
  static const std::array<std::uint32_t, 256> table = [] {
    std::array<std::uint32_t, 256> values{};
    for (std::uint32_t i = 0; i < values.size(); ++i) {
      std::uint32_t current = i;
      for (int bit = 0; bit < 8; ++bit) {
        current = (current & 1u) ? 0xEDB88320u ^ (current >> 1) : current >> 1;
      }
      values[i] = current;
    }
    return values;
  }();
  return table;
}

// 增量 CRC：流式写工作表时边写边算，避免为算校验和再读一遍数据。
std::uint32_t crc32_update(std::uint32_t state, const char* data, std::size_t size) {
  const auto& table = crc_table();
  for (std::size_t i = 0; i < size; ++i) {
    state = table[(state ^ static_cast<unsigned char>(data[i])) & 0xFFu] ^ (state >> 8);
  }
  return state;
}

std::uint32_t crc32(const std::string& data) {
  return crc32_update(0xFFFFFFFFu, data.data(), data.size()) ^ 0xFFFFFFFFu;
}

// ZIP（store，不压缩）：本地文件头 + 数据 + 中央目录 + 目录结束记录。
std::string zip_store(const std::vector<std::pair<std::string, std::string>>& files) {
  struct CentralEntry {
    std::string name;
    std::uint32_t crc = 0;
    std::uint32_t size = 0;
    std::uint32_t offset = 0;
  };

  std::string out;
  std::vector<CentralEntry> central;
  central.reserve(files.size());
  for (const auto& [name, data] : files) {
    const std::uint32_t crc = crc32(data);
    const std::uint32_t size = static_cast<std::uint32_t>(data.size());
    central.push_back(CentralEntry{name, crc, size, static_cast<std::uint32_t>(out.size())});

    put_u32(out, 0x04034b50u);
    put_u16(out, 10);  // version needed to extract（store）
    put_u16(out, 0);   // flags
    put_u16(out, 0);   // method: store
    put_u16(out, 0);   // mod time
    put_u16(out, 0x0021);  // mod date: 1980-01-01
    put_u32(out, crc);
    put_u32(out, size);
    put_u32(out, size);
    put_u16(out, static_cast<std::uint16_t>(name.size()));
    put_u16(out, 0);  // extra length
    out += name;
    out += data;
  }

  const std::uint32_t central_offset = static_cast<std::uint32_t>(out.size());
  for (const auto& entry : central) {
    put_u32(out, 0x02014b50u);
    put_u16(out, 20);  // version made by
    put_u16(out, 10);  // version needed
    put_u16(out, 0);
    put_u16(out, 0);
    put_u16(out, 0);
    put_u16(out, 0x0021);
    put_u32(out, entry.crc);
    put_u32(out, entry.size);
    put_u32(out, entry.size);
    put_u16(out, static_cast<std::uint16_t>(entry.name.size()));
    put_u16(out, 0);  // extra
    put_u16(out, 0);  // comment
    put_u16(out, 0);  // disk
    put_u16(out, 0);  // internal attributes
    put_u32(out, 0);  // external attributes
    put_u32(out, entry.offset);
    out += entry.name;
  }

  const std::uint32_t central_size = static_cast<std::uint32_t>(out.size()) - central_offset;
  put_u32(out, 0x06054b50u);
  put_u16(out, 0);
  put_u16(out, 0);
  put_u16(out, static_cast<std::uint16_t>(central.size()));
  put_u16(out, static_cast<std::uint16_t>(central.size()));
  put_u32(out, central_size);
  put_u32(out, central_offset);
  put_u16(out, 0);
  return out;
}

void write_u16(std::ostream& out, std::uint16_t value) {
  char bytes[2] = {static_cast<char>(value & 0xFF), static_cast<char>((value >> 8) & 0xFF)};
  out.write(bytes, sizeof(bytes));
}

void write_u32(std::ostream& out, std::uint32_t value) {
  char bytes[4] = {static_cast<char>(value & 0xFF), static_cast<char>((value >> 8) & 0xFF),
                   static_cast<char>((value >> 16) & 0xFF),
                   static_cast<char>((value >> 24) & 0xFF)};
  out.write(bytes, sizeof(bytes));
}

void write_local_header(std::ostream& out, const std::string& name, std::uint32_t crc,
                        std::uint32_t size) {
  write_u32(out, 0x04034b50u);
  write_u16(out, 10);  // version needed to extract（store）
  write_u16(out, 0);   // flags
  write_u16(out, 0);   // method: store
  write_u16(out, 0);   // mod time
  write_u16(out, 0x0021);  // mod date: 1980-01-01
  write_u32(out, crc);
  write_u32(out, size);
  write_u32(out, size);
  write_u16(out, static_cast<std::uint16_t>(name.size()));
  write_u16(out, 0);  // extra length
  out.write(name.data(), static_cast<std::streamsize>(name.size()));
}

void write_central_header(std::ostream& out, const std::string& name, std::uint32_t crc,
                          std::uint32_t size, std::uint32_t offset) {
  write_u32(out, 0x02014b50u);
  write_u16(out, 20);  // version made by
  write_u16(out, 10);  // version needed
  write_u16(out, 0);
  write_u16(out, 0);
  write_u16(out, 0);
  write_u16(out, 0x0021);
  write_u32(out, crc);
  write_u32(out, size);
  write_u32(out, size);
  write_u16(out, static_cast<std::uint16_t>(name.size()));
  write_u16(out, 0);  // extra
  write_u16(out, 0);  // comment
  write_u16(out, 0);  // disk
  write_u16(out, 0);  // internal attributes
  write_u32(out, 0);  // external attributes
  write_u32(out, offset);
  out.write(name.data(), static_cast<std::streamsize>(name.size()));
}

// 临时文件名带随机后缀，避免并发导出互相覆盖；进程退出后由调用方或析构清理。
std::string temp_path(const char* suffix) {
  std::random_device device;
  const std::uint64_t value =
      (static_cast<std::uint64_t>(device()) << 32) ^ static_cast<std::uint64_t>(device());
  char name[48] = {};
  std::snprintf(name, sizeof(name), "xiaotu-xlsx-%016llx%s",
                static_cast<unsigned long long>(value), suffix);
  return (std::filesystem::temp_directory_path() / name).string();
}

// 分块拷贝，峰值内存固定为 64KB。
bool copy_stream(std::istream& in, std::ostream& out, std::uint64_t expected) {
  std::vector<char> buffer(64 * 1024);
  std::uint64_t copied = 0;
  while (copied < expected) {
    const std::size_t chunk = static_cast<std::size_t>(
        std::min<std::uint64_t>(buffer.size(), expected - copied));
    in.read(buffer.data(), static_cast<std::streamsize>(chunk));
    const auto got = static_cast<std::size_t>(in.gcount());
    if (got == 0) return false;
    out.write(buffer.data(), static_cast<std::streamsize>(got));
    if (!out) return false;
    copied += got;
  }
  return true;
}


}  // namespace xiaotu::xlsx_detail
