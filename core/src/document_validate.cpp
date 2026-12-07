// 单据校验：validate_document 及其辅助函数；档案、额度与系统参数按职责查询。

#include "document_internal.h"
#include "document/archive_store.h"
#include "document/credit_store.h"
#include "document/document_writer.h"
#include "document/settings_store.h"

#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "xiaotu/audit.h"
#include "xiaotu/db.h"
#include "xiaotu/edition.h"
#include "xiaotu/error.h"
#include "xiaotu/log.h"
#include "xiaotu/partner_resolve.h"
#include "xiaotu/qty.h"

namespace xiaotu::document_internal {
namespace {

// 表头备注长度上限：200 个 UTF-8 码点。与前端 maxlength 同值，但以服务端为准。
constexpr std::size_t kMaxRemarkChars = 200;

bool is_sales_document(const std::string& doc_type) {
  return doc_type == "SAL_ORDER" || doc_type == "SAL_OUT" || doc_type == "SAL_RET";
}

std::string cents_text(std::int64_t cents) {
  char buffer[48];
  std::snprintf(buffer, sizeof(buffer), "%lld.%02lld", static_cast<long long>(cents / 100),
                static_cast<long long>(cents % 100));
  return std::string(buffer);
}

// 其他出入库的业务类型白名单：赠品两方向通用，期初只入库，领用与报损只出库；
// 其他单据一律清空，避免旧客户端误传脏值。
bool category_allowed(bool inbound, bool outbound, const std::string& category) {
  if (category == "GIFT" || category == "OTHER")
    return true;
  if (inbound)
    return category == "OPENING";
  if (outbound)
    return category == "USAGE" || category == "LOSS";
  return false;
}

std::string normalize_biz_category(const DocumentDefinition& definition, const std::string& value) {
  const bool inbound = definition.doc_type == "OTH_IN";
  const bool outbound = definition.doc_type == "OTH_OUT";
  if (!inbound && !outbound)
    return {};
  const std::string category = value.empty() ? "OTHER" : value;
  if (!category_allowed(inbound, outbound, category)) {
    throw AppError("INVALID_INPUT", inbound ? "其他入库的业务类型只能是赠品、期初或其他"
                                            : "其他出库的业务类型只能是赠品、领用、报损或其他");
  }
  return category;
}

// 按 UTF-8 码点计数：一个汉字算 1 个字符，不按字节数卡上限。
// 只统计非续接字节（0b10xxxxxx），非法序列也不会把长度算得比实际更小。
std::size_t utf8_char_count(std::string_view text) {
  std::size_t count = 0;
  for (const unsigned char ch : text) {
    if ((ch & 0xC0) != 0x80)
      ++count;
  }
  return count;
}

void validate_warehouses(Conn& conn, const DocInput& input, const DocumentDefinition& definition) {
  const bool cost_adjust = definition.stock_mode == StockMode::CostAdjust;
  if (!cost_adjust) {
    ensure_warehouse(conn, input.warehouse_id);
  }
  if (definition.stock_mode == StockMode::Transfer) {
    if (input.target_warehouse_id == 0) {
      throw AppError("INVALID_INPUT", "请选择调入仓库");
    }
    if (input.target_warehouse_id == input.warehouse_id) {
      throw AppError("INVALID_INPUT", "调出仓库与调入仓库不能相同");
    }
    ensure_warehouse(conn, input.target_warehouse_id);
  }
}

void validate_required_input(const DocInput& input, const DocumentDefinition& definition,
                             bool require_lines) {
  if ((require_lines || definition.stock_mode == StockMode::CostAdjust) && input.lines.empty()) {
    throw AppError("INVALID_INPUT", "请至少录入一行明细");
  }
  // 采购入库/退货必须填供应商：草稿可暂不填，审核时卡住。
  // 档案 ID 与名称快照都为空才算「没填」；历史文本往来单位仍可正常审核。
  if (require_lines && (definition.doc_type == "PUR_IN" || definition.doc_type == "PUR_RET") &&
      input.partner_id == 0 && input.partner.empty()) {
    throw AppError("INVALID_INPUT", "采购单据必须选择供应商");
  }
  // 表头备注：超长直接拒绝，不静默截断，避免用户以为原样保存。
  if (utf8_char_count(input.remark) > kMaxRemarkChars) {
    throw AppError("INVALID_INPUT", "单据备注最多 " + std::to_string(kMaxRemarkChars) + " 个字符");
  }
}

void fill_header_snapshot(Conn& conn, const DocInput& input, const DocumentDefinition& definition,
                          ValidatedDoc& validated) {
  validated.doc_date = input.doc_date.empty() ? today_text() : input.doc_date;
  if (validated.doc_date.size() != 10) {
    throw AppError("INVALID_INPUT", "单据日期格式应为 YYYY-MM-DD");
  }
  validated.biz_time = validated.doc_date + " " + now_text().substr(11);
  validated.partner = input.partner;
  validated.biz_category = normalize_biz_category(definition, input.biz_category);
  // 业务员只落在销售类单据；未指定保持 0 与空名称，停用职员仍允许历史使用。
  if (is_sales_document(definition.doc_type) && input.salesperson_id != 0) {
    std::string name;
    if (!archive_store::employee_name(conn, input.salesperson_id, name)) {
      throw AppError("NOT_FOUND", "业务员不存在或已删除");
    }
    validated.salesperson_id = input.salesperson_id;
    validated.salesperson_name = name;
  }

  // 引用了档案时以档案名称为准，并校验其可用性。
  if (input.partner_id != 0) {
    const char* label = definition.partner_kind == PartnerKind::Customer ? "客户不存在或已停用"
                                                                         : "供应商不存在或已停用";
    std::string name;
    if (!archive_store::archive_name(conn, definition.partner_kind == PartnerKind::Customer,
                                     input.partner_id, name)) {
      throw AppError("NOT_FOUND", label);
    }
    validated.partner = name;
  }
}

void validate_cost_adjust_line(Conn& conn, const DocLineInput& line, ValidatedDoc& validated) {
  if (line.warehouse_id == 0) {
    throw AppError("INVALID_INPUT", "成本调整单需逐行指定仓库");
  }
  ensure_warehouse(conn, line.warehouse_id);
  if (line.qty != 0 || line.price_cents != 0) {
    throw AppError("INVALID_INPUT", "成本调整单不改数量与单价");
  }
  if (line.adjust_cents == 0) {
    throw AppError("INVALID_INPUT", "调整金额不能为 0");
  }
  if (line.adjust_reason.empty()) {
    throw AppError("INVALID_INPUT", "请填写调整原因");
  }
  if (line.adjust_reason.size() > 100) {
    throw AppError("INVALID_INPUT", "调整原因最多 100 个字符");
  }
  if (!archive_store::item_active(conn, line.item_id)) {
    throw AppError("NOT_FOUND", "商品不存在或已停用");
  }
  validated.total_amount += line.adjust_cents;
}

void validate_trade_line(Conn& conn, const DocLineInput& line, bool allow_zero_qty,
                         ValidatedDoc& validated) {
  if (allow_zero_qty ? line.qty < 0 : line.qty <= 0) {
    throw AppError("INVALID_INPUT", allow_zero_qty ? "实盘数量不能为负数" : "数量必须大于 0");
  }
  if (line.price_cents < 0) {
    throw AppError("INVALID_INPUT", "单价不能为负数");
  }
  if (line.tax_rate_bp > 10000) {
    throw AppError("INVALID_INPUT", "税率不能超过 100%");
  }
  std::string unit;
  int decimals = 0;
  if (!archive_store::item_unit_decimals(conn, line.item_id, unit, decimals)) {
    throw AppError("NOT_FOUND", "商品不存在或已停用");
  }
  if (!qty_fits_decimals(line.qty, decimals)) {
    throw AppError("INVALID_INPUT", "数量小数位超过单位「" + unit + "」的精度（" +
                                        std::to_string(decimals) + " 位）");
  }
  validated.total_qty += line.qty;
  validated.total_amount += mul_qty_price(line.qty, line.price_cents);
}

void validate_line(Conn& conn, const DocumentDefinition& definition, const DocLineInput& line,
                   bool allow_zero_qty, ValidatedDoc& validated) {
  if (line.item_id == 0) {
    throw AppError("INVALID_INPUT", "明细行未选择商品");
  }
  if (definition.stock_mode == StockMode::CostAdjust) {
    validate_cost_adjust_line(conn, line, validated);
    return;
  }
  validate_trade_line(conn, line, allow_zero_qty, validated);
}

} // namespace

// 单据数额度只在新建（含草稿与下推）时校验；存量单据仍可查询、审核与导出。
void enforce_document_quota(Conn& conn) {
  const std::int64_t current = document_writer::document_count(conn);
  EditionPolicy::instance().check_quota("max_documents", current, 1);
}

// 系统参数缺失或脏值一律按默认的含税口径处理。
CostBasis current_cost_basis(Conn& conn) {
  return settings_store::cost_basis_is_net(conn) ? CostBasis::Net : CostBasis::Inclusive;
}

void ensure_warehouse(Conn& conn, std::int64_t warehouse_id) {
  if (warehouse_id == 0) {
    throw AppError("INVALID_INPUT", "请选择仓库");
  }
  if (!archive_store::warehouse_active(conn, warehouse_id)) {
    throw AppError("NOT_FOUND", "仓库不存在或已停用");
  }
}

namespace {

struct CreditLimit {
  std::int64_t amount = 0;
  std::int64_t seed_partner_id = 0;
  bool found = false;
};

CreditLimit load_credit_limit(Conn& conn, const DocInput& input) {
  CreditLimit result{.seed_partner_id = input.partner_id};
  std::int64_t partner_id = find_partner_for_archive(conn, PartnerSide::Customer, input.partner_id);
  if (partner_id == 0) {
    // 迁移前或异常数据：补建一次 partner（沿用原 id 并带上镜像额度）。
    partner_id = ensure_partner_for_archive(conn, PartnerSide::Customer, input.partner_id);
  }
  if (partner_id > 0) {
    result.seed_partner_id = partner_id;
    result.amount = credit_store::credit_limit_for_partner(conn, partner_id, result.found);
    return result;
  }
  // 档案缺失才回落到镜像，避免把客户额度当成 0（不限额）。
  result.amount = credit_store::credit_limit_for_customer(conn, input.partner_id, result.found);
  return result;
}

} // namespace

// 信用额度卡在销售出库审核（产生应收的那一刻），只做客户侧。
// 额度以 partner.credit_limit_cents 为准（v28 起为唯一来源），customer 表只是镜像；
// 合并过的客户由既有 partner 解析跟到保留的那条。额度 0 视为不限制；
// mode=warn 时首次返回 CREDIT_LIMIT_WARNING 由界面二次确认，确认后放行并写审计；
// mode=reject 直接拒绝。
void enforce_credit_limit(Conn& conn, const DocumentDefinition& definition, const DocInput& input,
                          const ValidatedDoc& validated, std::int64_t doc_id, bool confirm_credit,
                          const std::string& mode) {
  if (definition.doc_type != "SAL_OUT" || input.partner_id <= 0)
    return;
  const CreditLimit credit = load_credit_limit(conn, input);
  if (!credit.found || credit.amount <= 0)
    return;
  const std::int64_t limit = credit.amount;
  // 已占用要沿合并链汇总：台账按下单时的档案 id 记账，客户被并入保留档案后，
  // 新旧欠款都折算到同一棵合并树下，避免跨档案漏算导致额度被稀释。
  // 防御：深度上限 32（与 follow_merged 一致），防止脏数据成环死循环；
  // partner_id<=0 时退回按原始档案 id 单点汇总（镜像兜底场景）。
  const std::int64_t used = credit_store::merged_open_ar_ap_cents(conn, credit.seed_partner_id);
  const std::int64_t after = used + validated.total_amount;
  if (after <= limit)
    return;
  const std::string detail = "客户 " + validated.partner + " 信用额度 " + cents_text(limit) +
                             "，已占用 " + cents_text(used) + "，本次 " +
                             cents_text(validated.total_amount) + "，超出 " +
                             cents_text(after - limit);
  if (mode == "reject") {
    throw AppError("CREDIT_LIMIT_EXCEEDED", "超出客户信用额度：" + detail);
  }
  if (!confirm_credit) {
    throw AppError("CREDIT_LIMIT_WARNING", "超出客户信用额度：" + detail);
  }
  audit_write(conn, "credit_over_limit", "doc_header", doc_id, "", detail);
}

ValidatedDoc validate_document(Conn& conn, const DocInput& input,
                               const DocumentDefinition& definition, bool require_lines,
                               bool ensure_partner) {
  validate_warehouses(conn, input, definition);
  validate_required_input(input, definition, require_lines);

  const bool allow_zero_qty = definition.stock_mode == StockMode::Stocktake;
  ValidatedDoc validated;
  fill_header_snapshot(conn, input, definition, validated);
  for (const DocLineInput& line : input.lines) {
    validate_line(conn, definition, line, allow_zero_qty, validated);
  }
  validated.partner_key = partner_key_for_archive(
      conn,
      definition.partner_kind == PartnerKind::Customer ? PartnerSide::Customer
                                                       : PartnerSide::Supplier,
      input.partner_id, validated.partner, ensure_partner);
  return validated;
}

// 乐观锁：expected < 0 是老客户端，按无版本校验放行但要留痕。
void ensure_doc_version(std::int64_t doc_id, std::int64_t current, std::int64_t expected,
                        std::string_view action) {
  if (expected < 0) {
    log_warn("单据更新未带 version，按无版本校验放行: doc_id=" + std::to_string(doc_id) +
             " action=" + std::string(action));
    return;
  }
  if (current != expected) {
    throw AppError("VERSION_CONFLICT", "单据已被他人修改，请刷新后重试");
  }
}

std::string doc_detail(const std::string& doc_type, const ValidatedDoc& validated) {
  return "{\"doc_type\":\"" + doc_type + "\",\"qty\":\"" + qty_text(validated.total_qty) +
         "\",\"amount_cents\":" + std::to_string(validated.total_amount) + "}";
}

} // namespace xiaotu::document_internal
