#include "opening/opening_internal.h"

#include <cctype>

#include "xiaotu/audit.h"
#include "xiaotu/crud.h"

namespace xiaotu::opening_internal {

void reject(std::vector<OpeningIssue>& issues, int row, std::string column,
            std::string reason) {
  issues.push_back(OpeningIssue{row, std::move(column), std::move(reason)});
}

std::string trimmed(const std::string& value) { return trim_text(value); }

struct SignedDecimal {
  bool negative = false;
  std::string whole;
  std::string fraction;
};

bool split_signed_decimal(const std::string& value, SignedDecimal& parts) {
  std::size_t index = 0;
  if (value[index] == '-') {
    parts.negative = true;
    ++index;
  } else if (value[index] == '+') {
    ++index;
  }
  bool dot = false;
  for (; index < value.size(); ++index) {
    const char ch = value[index];
    if (ch == '.') {
      if (dot) return false;
      dot = true;
      continue;
    }
    if (!std::isdigit(static_cast<unsigned char>(ch))) return false;
    (dot ? parts.fraction : parts.whole).push_back(ch);
  }
  return true;
}

// 允许负数的十进制金额（资金账户期初可能为负），最多两位小数，不经过浮点。
bool parse_signed_money(const std::string& text, std::int64_t* cents) {
  const std::string value = trimmed(text);
  if (value.empty()) return false;
  SignedDecimal parts;
  if (!split_signed_decimal(value, parts)) return false;
  if (parts.whole.empty() && parts.fraction.empty()) return false;
  if (parts.fraction.size() > 2) return false;
  while (parts.fraction.size() < 2) parts.fraction.push_back('0');
  try {
    const std::int64_t amount =
        (parts.whole.empty() ? 0 : std::stoll(parts.whole)) * 100 +
        std::stoll(parts.fraction);
    *cents = parts.negative ? -amount : amount;
    return true;
  } catch (...) {
    return false;
  }
}

bool valid_date_digits(const std::string& text) {
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (i == 4 || i == 7) continue;
    if (!std::isdigit(static_cast<unsigned char>(text[i]))) return false;
  }
  return true;
}

bool valid_date(const std::string& text) {
  if (text.size() != 10 || text[4] != '-' || text[7] != '-') return false;
  if (!valid_date_digits(text)) return false;
  const int month = std::stoi(text.substr(5, 2));
  const int day = std::stoi(text.substr(8, 2));
  return month >= 1 && month <= 12 && day >= 1 && day <= 31;
}

// 单据日期取导入当天；时间统一走 audit_stamp 的本地时间。
std::string today_text() { return audit_stamp().at.substr(0, 10); }

std::unordered_map<std::string, WarehouseRef> load_warehouses(Conn& conn) {
  std::unordered_map<std::string, WarehouseRef> result;
  Stmt stmt(conn, "SELECT id, code, name FROM warehouse WHERE is_deleted = 0;");
  while (stmt.step()) result.emplace(stmt.text(1), WarehouseRef{stmt.i64(0), stmt.text(2)});
  return result;
}

std::unordered_map<std::string, ItemRef> load_items(Conn& conn) {
  std::unordered_map<std::string, ItemRef> result;
  Stmt stmt(conn,
            "SELECT i.id, i.code, COALESCE(u.qty_decimals, 4) FROM item i"
            " LEFT JOIN unit u ON u.id = i.unit_id WHERE i.is_deleted = 0;");
  while (stmt.step()) {
    result.emplace(stmt.text(1), ItemRef{stmt.i64(0), static_cast<int>(stmt.i64(2))});
  }
  return result;
}

std::unordered_map<std::string, PartnerRef> load_partners(Conn& conn, const char* table) {
  std::unordered_map<std::string, PartnerRef> result;
  Stmt stmt(conn, "SELECT id, code, name FROM " + std::string(table) + " WHERE is_deleted = 0;");
  while (stmt.step()) result.emplace(stmt.text(1), PartnerRef{stmt.i64(0), stmt.text(2)});
  return result;
}

std::unordered_map<std::string, AccountRef> load_accounts(Conn& conn) {
  std::unordered_map<std::string, AccountRef> result;
  Stmt stmt(conn, "SELECT id, code FROM fund_account WHERE is_deleted = 0;");
  while (stmt.step()) result.emplace(stmt.text(1), AccountRef{stmt.i64(0)});
  return result;
}

}  // namespace xiaotu::opening_internal
