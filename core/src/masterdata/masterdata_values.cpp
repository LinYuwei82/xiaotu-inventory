#include "masterdata/masterdata_internal.h"

#include <cctype>
#include <cstdio>

namespace xiaotu::masterdata_internal {
namespace {

bool is_yes(const std::string& value) {
  std::string lower;
  lower.reserve(value.size());
  for (const char ch : value) {
    lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
  }
  return value == "是" || value == "启用" || lower == "true" || value == "1";
}

bool is_no(const std::string& value) {
  std::string lower;
  lower.reserve(value.size());
  for (const char ch : value) {
    lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
  }
  return value == "否" || value == "停用" || lower == "false" || value == "0";
}

bool append_scaled_digit(char ch, bool& dot, std::string& whole, std::string& fraction) {
  if (ch == '.') {
    if (dot) return false;
    dot = true;
    return true;
  }
  if (!std::isdigit(static_cast<unsigned char>(ch))) return false;
  (dot ? fraction : whole).push_back(ch);
  return true;
}

bool scan_scaled_decimal(const std::string& text, std::string& whole, std::string& fraction) {
  std::size_t index = 0;
  while (index < text.size() && std::isspace(static_cast<unsigned char>(text[index]))) ++index;
  bool dot = false;
  for (; index < text.size(); ++index) {
    const char ch = text[index];
    if (std::isspace(static_cast<unsigned char>(ch))) break;
    if (!append_scaled_digit(ch, dot, whole, fraction)) return false;
  }
  while (index < text.size() && std::isspace(static_cast<unsigned char>(text[index]))) ++index;
  return index == text.size() && !whole.empty();
}

// 百分数与金额都按「最多两位小数的十进制」解析，换成整数（万分比 / 分），不经过浮点。
bool parse_scaled_decimal(const std::string& text, std::int64_t scale, std::int64_t* value) {
  if (text.empty() || scale <= 0) return false;
  std::string whole;
  std::string fraction;
  if (!scan_scaled_decimal(text, whole, fraction) || fraction.size() > 2) return false;
  while (fraction.size() < 2) fraction.push_back('0');
  try {
    const std::int64_t amount = std::stoll(whole) * scale + std::stoll(fraction) * (scale / 100);
    if (amount < 0) return false;
    *value = amount;
    return true;
  } catch (...) {
    return false;
  }
}

}  // namespace

BoolCell parse_bool(const std::string& text) {
  BoolCell cell;
  if (text.empty()) return cell;
  cell.present = true;
  if (is_yes(text)) {
    cell.value = true;
  } else if (is_no(text)) {
    cell.value = false;
  } else {
    cell.valid = false;
  }
  return cell;
}

bool parse_tax_bp(const std::string& text, std::int64_t* bp) {
  return parse_scaled_decimal(text, 100, bp);
}

bool parse_money_cents(const std::string& text, std::int64_t* cents) {
  return parse_scaled_decimal(text, 100, cents);
}

std::string format_scaled_2(std::int64_t value) {
  char buffer[32];
  std::snprintf(buffer, sizeof(buffer), "%lld.%02lld",
                static_cast<long long>(value / 100), static_cast<long long>(value % 100));
  return std::string(buffer);
}

std::string safe_filename(std::string_view filename) {
  std::string value(filename);
  for (char& ch : value) {
    if (static_cast<unsigned char>(ch) < 0x20 || ch == '/' || ch == '\\') ch = '_';
  }
  if (value.empty()) value = "import.xlsx";
  if (value.size() > 120) value.resize(120);
  return value;
}

void reject_row(std::vector<ImportIssue>& issues, int row, std::string column,
                std::string reason) {
  issues.push_back(ImportIssue{row, std::move(column), std::move(reason)});
}

void set_optional_text(const std::string& cell, bool& present, std::string& target) {
  if (cell.empty()) return;
  present = true;
  target = cell;
}

void apply_status(const std::string& cell, int row, bool& present, bool& status,
                  std::vector<ImportIssue>& issues) {
  const BoolCell parsed = parse_bool(cell);
  if (!parsed.valid) {
    reject_row(issues, row, "启用", "应为 是/否、1/0、TRUE/FALSE 或 启用/停用");
  } else if (parsed.present) {
    present = true;
    status = parsed.value;
  }
}

}  // namespace xiaotu::masterdata_internal
