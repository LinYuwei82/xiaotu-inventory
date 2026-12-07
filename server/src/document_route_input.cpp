#include "document_routes_internal.h"

#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <string>

#include "xiaotu/context.h"
#include "xiaotu/csv.h"
#include "xiaotu/error.h"
#include "xiaotu/http_guard.h"
#include "xiaotu/http_json.h"
#include "xiaotu/http_util.h"
#include "xiaotu/permissions.h"
#include "xiaotu/qty.h"

namespace xiaotu::document_route_detail {

// 成本调整单的审核 / 反审核用 cost.adjust；路由先做 document.write 粗筛，
// 这里再按单据类型补一次权限校验。起草与改草稿仍走 document.write，
// 等于「操作员提申请、管理员批」。
void require_doc_audit(const std::string& doc_type) {
  const DocumentDefinition* definition = find_document_definition(doc_type);
  if (definition != nullptr && definition->write_permission != "document.write" &&
      !role_has_permission(current_context().role, definition->write_permission)) {
    throw AppError("FORBIDDEN", "没有权限执行该操作");
  }
}

// 数量按十进制字符串传入（如 "12.3456"），避免 JSON 数字被解析成浮点。
// 兼容旧客户端：整数数字按「单位个数」理解，浮点数字直接拒绝。
Qty parse_qty_field(const nlohmann::json& value) {
  if (value.is_string()) {
    const auto parsed = parse_qty(value.get_ref<const std::string&>());
    if (!parsed.has_value()) {
      throw AppError("INVALID_INPUT", "数量格式不正确，最多 4 位小数：" + value.get<std::string>());
    }
    return *parsed;
  }
  if (value.is_number_integer()) {
    const std::int64_t units = value.get<std::int64_t>();
    if (units < 0) {
      throw AppError("INVALID_INPUT", "数量不能为负数");
    }
    // 整数同样受 100 万单位上限约束：字符串形态已由 parse_qty 拦截，
    // 这里不拦会让 qty*price 溢出，写出错误的金额与结存。
    if (units > kQtyLimit / kQtyScale) {
      throw AppError("INVALID_INPUT",
                     "数量超出上限（最多 1000000 个单位）：" + std::to_string(units));
    }
    return qty_from_int(units);
  }
  throw AppError("INVALID_INPUT", "数量请使用十进制字符串，例如 \"1.25\"");
}

nlohmann::json summary_to_json(const DocSummary& summary) {
  return nlohmann::json{
      {"id", summary.id},
      {"doc_no", summary.doc_no},
      {"doc_date", summary.doc_date},
      {"warehouse_name", summary.warehouse_name},
      {"customer", summary.customer},
      {"biz_category", summary.biz_category},
      {"salesperson_id", summary.salesperson_id},
      {"salesperson_name", summary.salesperson_name},
      {"remark", summary.remark},
      {"total_qty", qty_text(summary.total_qty)},
      {"converted_qty", qty_text(summary.converted_qty)},
      {"total_amount_cents", summary.total_amount_cents},
      {"status", summary.status},
      {"order_status", summary.order_status},
      {"version", summary.version},
      {"created_at", summary.created_at},
  };
}

nlohmann::json detail_to_json(const DocDetail& detail) {
  nlohmann::json lines = nlohmann::json::array();
  for (const auto& line : detail.lines) {
    lines.push_back(nlohmann::json{
        {"id", line.id},
        {"item_id", line.item_id},
        {"qty", qty_text(line.qty)},
        {"price_cents", line.price_cents},
        {"converted_qty", qty_text(line.converted_qty)},
        {"remaining_qty", qty_text(line.qty - line.converted_qty)},
        {"source_order_line_id", line.source_order_line_id},
        {"warehouse_id", line.warehouse_id},
        {"adjust_cents", line.adjust_cents},
        {"adjust_reason", line.adjust_reason},
        {"tax_rate_bp", line.tax_rate_bp},
        {"price_includes_tax", line.price_includes_tax},
        {"net_cents", line.net_cents},
        {"tax_cents", line.tax_cents},
    });
  }
  return nlohmann::json{
      {"id", detail.id},
      {"doc_no", detail.doc_no},
      {"doc_type", detail.doc_type},
      {"doc_date", detail.doc_date},
      {"warehouse_id", detail.warehouse_id},
      {"target_warehouse_id", detail.target_warehouse_id},
      {"partner_id", detail.partner_id},
      {"partner", detail.partner},
      {"biz_category", detail.biz_category},
      {"salesperson_id", detail.salesperson_id},
      {"salesperson_name", detail.salesperson_name},
      {"remark", detail.remark},
      {"status", detail.status},
      {"order_status", detail.order_status},
      {"version", detail.version},
      {"total_qty", qty_text(detail.total_qty)},
      {"total_amount_cents", detail.total_amount_cents},
      {"total_net_cents", detail.total_net_cents},
      {"total_tax_cents", detail.total_tax_cents},
      {"total_with_tax_cents", detail.total_with_tax_cents},
      {"lines", lines},
  };
}

// 乐观锁版本：老客户端不带 version，返回 -1 表示跳过校验（core 会写日志）。
std::int64_t request_version(const httplib::Request& req) {
  if (req.has_param("version")) {
    return parse_id(req.get_param_value("version"));
  }
  if (req.body.empty()) return -1;
  try {
    const nlohmann::json body = nlohmann::json::parse(req.body);
    if (body.contains("version") && body["version"].is_number()) {
      return body["version"].get<std::int64_t>();
    }
  } catch (const nlohmann::json::exception&) {
    // 没有合法 JSON body：按老客户端处理
  }
  return -1;
}

DocInput input_from_json(const nlohmann::json& body) {
  DocInput input;
  input.doc_type = body.value("doc_type", std::string{});
  input.warehouse_id = body.value("warehouse_id", std::int64_t{0});
  input.doc_date = body.value("doc_date", std::string{});
  input.target_warehouse_id = body.value("target_warehouse_id", std::int64_t{0});
  input.partner_id = body.value("partner_id", std::int64_t{0});
  input.partner = body.value("partner", std::string{});
  input.biz_category = body.value("biz_category", std::string{});
  input.salesperson_id = body.value("salesperson_id", std::int64_t{0});
  input.remark = body.value("remark", std::string{});
  // 幂等键与乐观锁版本：老客户端不传时保持空串 / -1，按无幂等、无版本校验放行。
  input.request_id = body.value("request_id", std::string{});
  if (body.contains("version") && !body["version"].is_null()) {
    input.version = body.value("version", std::int64_t{-1});
  }
  if (body.contains("lines") && body["lines"].is_array()) {
    for (const auto& item : body["lines"]) {
      DocLineInput line;
      line.item_id = item.value("item_id", std::int64_t{0});
      if (item.contains("qty")) {
        line.qty = parse_qty_field(item["qty"]);
      }
      line.price_cents = item.value("price_cents", std::int64_t{0});
      line.warehouse_id = item.value("warehouse_id", std::int64_t{0});
      line.adjust_cents = item.value("adjust_cents", std::int64_t{0});
      line.adjust_reason = item.value("adjust_reason", std::string{});
      if (item.contains("tax_rate_bp") && !item["tax_rate_bp"].is_null()) {
        line.tax_rate_bp = item.value("tax_rate_bp", std::int64_t{-1});
      }
      line.price_includes_tax = item.value("price_includes_tax", false);
      input.lines.push_back(line);
    }
  }
  return input;
}

// 单据导出与打印共用同一批列，金额由整数分换算成元，两位小数。
std::string export_yuan(std::int64_t cents) {
  const bool negative = cents < 0;
  const std::int64_t abs = negative ? -cents : cents;
  std::string fraction = std::to_string(abs % 100);
  if (fraction.size() < 2) fraction.insert(0, 2 - fraction.size(), '0');
  return (negative ? "-" : "") + std::to_string(abs / 100) + "." + fraction;
}

std::string rate_text(std::int64_t bp) {
  std::string text = std::to_string(bp / 100);
  if (bp % 100 != 0) {
    char buffer[8];
    std::snprintf(buffer, sizeof(buffer), ".%02lld", static_cast<long long>(bp % 100));
    std::string fraction = buffer;
    while (!fraction.empty() && fraction.back() == '0') fraction.pop_back();
    text += fraction;
  }
  return text + "%";
}

void append_csv_row(std::string& out, const std::vector<std::string>& fields) {
  for (std::size_t i = 0; i < fields.size(); ++i) {
    if (i != 0) out += ',';
    out += csv_escape(fields[i]);
  }
  out += "\r\n";
}

// 单据列表面板的新参数：任一出现即走「筛选 + 分页 + 合计」分支，
// 完全不带时仍返回原来的 JSON 数组，老前端不受影响。
bool has_list_filter(const httplib::Request& req) {
  static const char* const kNames[] = {"page",       "page_size",  "keyword",
                                       "date_from",  "date_to",    "status",
                                       "amount_min", "amount_max"};
  for (const char* name : kNames) {
    if (req.has_param(name)) return true;
  }
  return false;
}

std::string param_or_empty(const httplib::Request& req, const char* name) {
  return req.has_param(name) ? req.get_param_value(name) : std::string{};
}

// 分页参数按十进制整数解析，非法值明确报错而不是静默取默认。
std::int64_t parse_int_param(const httplib::Request& req, const char* name,
                             std::int64_t fallback) {
  if (!req.has_param(name)) return fallback;
  const std::string raw = req.get_param_value(name);
  if (raw.empty()) return fallback;
  try {
    std::size_t consumed = 0;
    const std::int64_t value = std::stoll(raw, &consumed, 10);
    if (consumed != raw.size()) throw std::invalid_argument(raw);
    return value;
  } catch (const std::exception&) {
    throw AppError("INVALID_INPUT", std::string("参数格式不正确: ") + name);
  }
}

std::string strip_amount_blanks(const std::string& raw) {
  std::string text;
  for (const char ch : raw) {
    if (ch != ' ' && ch != '\t') text.push_back(ch);
  }
  return text;
}

// 逐字符拆出整数与小数部分，最多一个小数点，非法字符立即报错。
void split_amount_digits(const std::string& raw, const std::string& text, std::size_t index,
                         std::string& whole, std::string& fraction) {
  bool has_dot = false;
  for (; index < text.size(); ++index) {
    const char ch = text[index];
    if (ch == '.') {
      if (has_dot) throw AppError("INVALID_INPUT", "金额格式不正确: " + raw);
      has_dot = true;
      continue;
    }
    if (ch < '0' || ch > '9') throw AppError("INVALID_INPUT", "金额格式不正确: " + raw);
    (has_dot ? fraction : whole).push_back(ch);
  }
}

void require_amount_digits(const std::string& raw, const std::string& whole,
                           const std::string& fraction) {
  if (whole.empty() && fraction.empty()) {
    throw AppError("INVALID_INPUT", "金额格式不正确: " + raw);
  }
  if (fraction.size() > 2) {
    throw AppError("INVALID_INPUT", "金额最多两位小数: " + raw);
  }
}

// 金额按「元」字符串接收（最多两位小数），全程整数解析后换算成分，不用浮点累加。
std::int64_t parse_yuan_cents(const std::string& raw) {
  const std::string text = strip_amount_blanks(raw);
  if (text.empty()) return 0;
  bool negative = false;
  std::size_t index = 0;
  if (text[0] == '+' || text[0] == '-') {
    negative = text[0] == '-';
    index = 1;
  }
  std::string whole;
  std::string fraction;
  split_amount_digits(raw, text, index, whole, fraction);
  require_amount_digits(raw, whole, fraction);
  if (negative) throw AppError("INVALID_INPUT", "金额不能为负数: " + raw);
  while (fraction.size() < 2) fraction.push_back('0');
  try {
    return std::stoll((whole.empty() ? "0" : whole) + fraction, nullptr, 10);
  } catch (const std::exception&) {
    throw AppError("INVALID_INPUT", "金额超出范围: " + raw);
  }
}

// 单据列表的筛选与分页参数：/api/documents 的兼容分支与 /api/documents/page 共用。
DocListQuery build_list_query(const httplib::Request& req, std::string doc_type) {
  DocListQuery query;
  query.doc_type = std::move(doc_type);
  query.keyword = param_or_empty(req, "keyword");
  query.date_from = param_or_empty(req, "date_from");
  query.date_to = param_or_empty(req, "date_to");
  query.status = param_or_empty(req, "status");
  // 金额按「元」字符串接收，服务端整数换算成分。
  query.amount_min_cents = parse_yuan_cents(param_or_empty(req, "amount_min"));
  query.amount_max_cents = parse_yuan_cents(param_or_empty(req, "amount_max"));
  query.page = static_cast<int>(
      std::clamp<std::int64_t>(parse_int_param(req, "page", 1), 1, 1000000));
  query.page_size = static_cast<int>(
      std::clamp<std::int64_t>(parse_int_param(req, "page_size", 20), 1, 100));
  return query;
}

}  // namespace xiaotu::document_route_detail
