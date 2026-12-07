#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace xiaotu {

// 数量统一用 4 位小数的定点整数存储：1 个单位存为 10000。
// 代码里只做整数加减乘与整数除法，不出现浮点。
using Qty = std::int64_t;
inline constexpr Qty kQtyScale = 10000;
inline constexpr int kQtyMaxDecimals = 4;
// 上限 100 万个单位，避免数量与单价相乘时溢出。
inline constexpr Qty kQtyLimit = 10000000000LL;

inline Qty qty_from_int(std::int64_t value) { return value * kQtyScale; }

namespace qty_detail {

inline bool parse_whole_digits(std::string_view text, std::size_t& pos,
                               std::int64_t& whole) {
  const std::size_t start = pos;
  int digits = 0;
  while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
    whole = whole * 10 + (text[pos] - '0');
    ++digits;
    ++pos;
    if (digits > 9) return false;
  }
  return pos > start;
}

inline bool parse_fraction_digits(std::string_view text, std::size_t& pos,
                                   int max_decimals, std::int64_t& fraction) {
  if (pos == text.size() || text[pos] != '.') return true;
  ++pos;
  const std::size_t start = pos;
  int digits = 0;
  while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
    if (digits >= max_decimals) return false;
    fraction = fraction * 10 + (text[pos] - '0');
    ++digits;
    ++pos;
  }
  if (pos == start) return false;
  for (int i = digits; i < kQtyMaxDecimals; ++i) fraction *= 10;
  return true;
}

}  // namespace qty_detail

// 十进制文本 → 定点整数。最多 max_decimals 位小数，不接受正号、指数、空串与负数。
// 返回 nullopt 表示格式不合法或超出允许的小数位。
inline std::optional<Qty> parse_qty(std::string_view text,
                                    int max_decimals = kQtyMaxDecimals) {
  if (text.empty() || max_decimals < 0 || max_decimals > kQtyMaxDecimals) {
    return std::nullopt;
  }
  std::size_t pos = text.front() == '-' ? 1 : 0;
  const bool negative = pos == 1;
  if (pos == text.size()) return std::nullopt;

  std::int64_t whole = 0;
  std::int64_t fraction = 0;
  if (!qty_detail::parse_whole_digits(text, pos, whole) ||
      !qty_detail::parse_fraction_digits(text, pos, max_decimals, fraction) ||
      pos != text.size()) {
    return std::nullopt;
  }
  const Qty scaled = whole * kQtyScale + fraction;
  if (scaled > kQtyLimit) return std::nullopt;
  return negative ? -scaled : scaled;
}

// 定点整数 → 十进制文本，最多 4 位小数并去掉末尾 0；整数不显示小数点。
inline std::string qty_text(Qty qty) {
  const bool negative = qty < 0;
  const Qty absolute = negative ? -qty : qty;
  std::string fraction = std::to_string(absolute % kQtyScale);
  if (fraction.size() < static_cast<std::size_t>(kQtyMaxDecimals)) {
    fraction.insert(0, static_cast<std::size_t>(kQtyMaxDecimals) - fraction.size(), '0');
  }
  while (!fraction.empty() && fraction.back() == '0') {
    fraction.pop_back();
  }
  return (negative ? "-" : "") + std::to_string(absolute / kQtyScale) +
         (fraction.empty() ? "" : "." + fraction);
}

// 数量（定点整数）× 单价（分）→ 金额（分），四舍五入到分。
inline std::int64_t mul_qty_price(Qty qty, std::int64_t price_cents) {
  const std::int64_t numerator = qty * price_cents;
  if (numerator >= 0) {
    return (numerator + kQtyScale / 2) / kQtyScale;
  }
  return -((-numerator + kQtyScale / 2) / kQtyScale);
}

// 数量是否符合单位精度：1 件（0 位）必须是 10000 的整数倍，千克（3 位）是 10 的整数倍。
inline bool qty_fits_decimals(Qty qty, int decimals) {
  if (decimals < 0) {
    decimals = 0;
  }
  if (decimals > kQtyMaxDecimals) {
    decimals = kQtyMaxDecimals;
  }
  Qty step = 1;
  for (int i = decimals; i < kQtyMaxDecimals; ++i) {
    step *= 10;
  }
  return qty % step == 0;
}

}  // namespace xiaotu
