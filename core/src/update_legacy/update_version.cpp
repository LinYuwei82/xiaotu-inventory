#include "xiaotu/update.h"

#include <array>
#include <cctype>
#include <optional>
#include <string>
#include <string_view>

#ifndef XIAOTU_VERSION
#define XIAOTU_VERSION "0.9.0"
#endif
#ifndef XIAOTU_BUILD
#define XIAOTU_BUILD 1
#endif
#ifndef XIAOTU_API_VERSION
#define XIAOTU_API_VERSION 1
#endif

namespace xiaotu {
namespace {

// Howard Hinnant 的 days_from_civil，不依赖时区与系统 timegm。
std::int64_t days_from_civil(int year, unsigned month, unsigned day) {
  year -= month <= 2;
  const int era = (year >= 0 ? year : year - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(year - era * 400);
  const unsigned doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return static_cast<std::int64_t>(era) * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

bool parse_int_field(std::string_view text, int& out) {
  if (text.empty()) {
    return false;
  }
  int value = 0;
  for (const char ch : text) {
    if (!std::isdigit(static_cast<unsigned char>(ch))) {
      return false;
    }
    value = value * 10 + (ch - '0');
    if (value > 100000) {
      return false;
    }
  }
  out = value;
  return true;
}

bool parse_utc_fields(std::string_view text, std::array<int, 6>& fields) {
  constexpr std::size_t kOffsets[] = {0, 5, 8, 11, 14, 17};
  constexpr std::size_t kLengths[] = {4, 2, 2, 2, 2, 2};
  for (std::size_t i = 0; i < fields.size(); ++i) {
    if (!parse_int_field(text.substr(kOffsets[i], kLengths[i]), fields[i])) {
      return false;
    }
  }
  return true;
}

bool valid_utc_calendar(const std::array<int, 6>& fields) {
  const int month = fields[1];
  const int day = fields[2];
  const int hour = fields[3];
  const int minute = fields[4];
  const int second = fields[5];
  return month >= 1 && month <= 12 && day >= 1 && day <= 31 && hour <= 23 && minute <= 59 &&
         second <= 60;
}

bool parse_version_piece(std::string_view piece, int& value) {
  if (piece.empty()) {
    return false;
  }
  int parsed = 0;
  for (const char ch : piece) {
    if (!std::isdigit(static_cast<unsigned char>(ch))) {
      return false;
    }
    parsed = parsed * 10 + (ch - '0');
    if (parsed > 100000) {
      return false;
    }
  }
  value = parsed;
  return true;
}

} // namespace

bool parse_product_version(std::string_view text, ProductVersion& out) {
  std::string_view rest = text;
  int parts[3] = {0, 0, 0};
  for (int i = 0; i < 3; ++i) {
    const std::size_t dot = rest.find('.');
    const std::string_view piece = dot == std::string_view::npos ? rest : rest.substr(0, dot);
    if (!parse_version_piece(piece, parts[i])) {
      return false;
    }
    if (i < 2) {
      if (dot == std::string_view::npos) {
        return false;
      }
      rest = rest.substr(dot + 1);
    } else if (dot != std::string_view::npos) {
      return false;
    }
  }
  out = ProductVersion{parts[0], parts[1], parts[2]};
  return true;
}

int compare_product_version(const ProductVersion& a, const ProductVersion& b) {
  if (a.major != b.major) {
    return a.major < b.major ? -1 : 1;
  }
  if (a.minor != b.minor) {
    return a.minor < b.minor ? -1 : 1;
  }
  if (a.patch != b.patch) {
    return a.patch < b.patch ? -1 : 1;
  }
  return 0;
}

std::string format_product_version(const ProductVersion& version) {
  return std::to_string(version.major) + "." + std::to_string(version.minor) + "." +
         std::to_string(version.patch);
}

const char* current_product_version() {
  return XIAOTU_VERSION;
}

std::int64_t current_build_number() {
  return static_cast<std::int64_t>(XIAOTU_BUILD);
}

int current_api_version() {
  return XIAOTU_API_VERSION;
}

bool is_newer_product_version(std::string_view target, std::string_view current) {
  ProductVersion target_version{};
  ProductVersion current_version{};
  if (!parse_product_version(target, target_version) ||
      !parse_product_version(current, current_version)) {
    return false;
  }
  return compare_product_version(target_version, current_version) > 0;
}

bool is_update_newer(std::string_view remote_version, std::int64_t remote_build,
                     std::string_view local_version, std::int64_t local_build) {
  ProductVersion remote{};
  ProductVersion local{};
  if (!parse_product_version(remote_version, remote) ||
      !parse_product_version(local_version, local)) {
    return false;
  }
  const int order = compare_product_version(remote, local);
  if (order != 0) {
    return order > 0;
  }
  if (local_build <= 0) {
    return false;
  }
  return remote_build > local_build;
}

bool is_same_product_version(std::string_view a, std::string_view b) {
  ProductVersion left{};
  ProductVersion right{};
  if (!parse_product_version(a, left) || !parse_product_version(b, right)) {
    return false;
  }
  return compare_product_version(left, right) == 0;
}

std::optional<std::int64_t> parse_iso8601_utc(std::string_view text) {
  if (text.size() != 20 || text[4] != '-' || text[7] != '-' || text[10] != 'T' || text[13] != ':' ||
      text[16] != ':' || text[19] != 'Z') {
    return std::nullopt;
  }
  std::array<int, 6> fields{};
  if (!parse_utc_fields(text, fields) || !valid_utc_calendar(fields)) {
    return std::nullopt;
  }
  return days_from_civil(fields[0], static_cast<unsigned>(fields[1]),
                         static_cast<unsigned>(fields[2])) *
             86400 +
         static_cast<std::int64_t>(fields[3]) * 3600 + static_cast<std::int64_t>(fields[4]) * 60 +
         fields[5];
}

int compare_dotted_version(std::string_view a, std::string_view b) {
  auto next = [](std::string_view& text) -> int {
    if (text.empty()) {
      return 0;
    }
    const std::size_t dot = text.find('.');
    const std::string_view piece = dot == std::string_view::npos ? text : text.substr(0, dot);
    int value = 0;
    for (const char ch : piece) {
      if (!std::isdigit(static_cast<unsigned char>(ch))) {
        break;
      }
      value = value * 10 + (ch - '0');
    }
    text = dot == std::string_view::npos ? std::string_view{} : text.substr(dot + 1);
    return value;
  };
  for (int i = 0; i < 4; ++i) {
    const int left = next(a);
    const int right = next(b);
    if (left != right) {
      return left < right ? -1 : 1;
    }
  }
  return 0;
}

} // namespace xiaotu
