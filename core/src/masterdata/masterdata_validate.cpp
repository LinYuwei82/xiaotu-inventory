#include "masterdata/masterdata_internal.h"

#include <unordered_set>

namespace xiaotu::masterdata_internal {
namespace {

using ItemByCode = std::unordered_map<std::string, ItemRecord const*>;

ItemByCode item_index(const std::vector<ItemRecord>& records,
                      std::unordered_map<std::string, std::string>& barcode_owner) {
  ItemByCode by_code;
  for (const auto& record : records) {
    by_code.emplace(record.row.code, &record);
    if (record.barcodes.empty()) {
      if (!record.row.barcode.empty()) barcode_owner.emplace(record.row.barcode, record.row.code);
    } else {
      for (const auto& code : record.barcodes) barcode_owner.emplace(code, record.row.code);
    }
  }
  return by_code;
}

void validate_item_name(const std::string& cell, ItemPlan& plan,
                        std::vector<ImportIssue>& issues) {
  if (cell.empty()) {
    if (plan.current == nullptr) reject_row(issues, plan.row, "商品名称", "新增商品时不能为空");
    return;
  }
  plan.has_name = true;
  plan.name = cell;
}

void validate_item_unit(const std::string& cell, const UnitLookup& units, ItemPlan& plan,
                        std::vector<ImportIssue>& issues) {
  if (cell.empty()) {
    if (plan.current == nullptr) reject_row(issues, plan.row, "计量单位", "新增商品时不能为空");
    return;
  }
  std::int64_t unit_id = 0;
  const std::string reason = units.resolve(cell, &unit_id);
  if (!reason.empty()) {
    reject_row(issues, plan.row, "计量单位", reason);
    return;
  }
  plan.has_unit = true;
  plan.unit_id = unit_id;
  for (const auto& unit : units.units) {
    if (unit.id == unit_id) plan.unit_name = unit.name;
  }
}

void validate_item_category(const std::string& cell, const CategoryLookup& categories,
                            ItemPlan& plan, std::vector<ImportIssue>& issues) {
  if (cell.empty()) return;
  std::int64_t category_id = 0;
  const std::string reason = categories.resolve(cell, &category_id);
  if (reason.empty()) {
    plan.has_category = true;
    plan.category_id = category_id;
  } else {
    reject_row(issues, plan.row, "分类路径", reason);
  }
}

void validate_item_tax(const std::string& cell, ItemPlan& plan,
                       std::vector<ImportIssue>& issues) {
  if (cell.empty()) return;
  std::int64_t bp = 0;
  if (!parse_tax_bp(cell, &bp) || bp > 10000) {
    reject_row(issues, plan.row, "税率%", "应为 0–100 的百分数，最多两位小数");
  } else {
    plan.has_tax = true;
    plan.tax_rate_bp = bp;
  }
}

std::vector<std::string> split_barcodes(const std::string& cell) {
  std::vector<std::string> codes;
  std::size_t begin = 0;
  while (begin <= cell.size()) {
    const auto end = cell.find('|', begin);
    std::string code = cell.substr(begin, end == std::string::npos ? std::string::npos
                                                                  : end - begin);
    const auto first = code.find_first_not_of(" \t\r\n");
    if (first != std::string::npos) {
      code = code.substr(first, code.find_last_not_of(" \t\r\n") - first + 1);
    } else {
      code.clear();
    }
    codes.push_back(std::move(code));
    if (end == std::string::npos) break;
    begin = end + 1;
  }
  return codes;
}

void validate_item_barcodes(const std::string& cell, ItemPlan& plan,
                            const std::unordered_map<std::string, std::string>& barcode_owner,
                            std::unordered_map<std::string, int>& seen_barcode,
                            std::vector<ImportIssue>& issues) {
  if (cell.empty()) return;
  // 多个码用 | 分隔，第一个是主码；同一行重复、与其他商品冲突都整批拒绝。
  std::unordered_set<std::string> local;
  bool valid = true;
  std::vector<std::string> codes;
  for (const std::string& code : split_barcodes(cell)) {
    if (code.empty()) continue;
    if (!local.insert(code).second) {
      reject_row(issues, plan.row, "条码", "同一行条码重复：" + code);
      valid = false;
    } else if (const auto owner = barcode_owner.find(code);
               owner != barcode_owner.end() && owner->second != plan.code) {
      reject_row(issues, plan.row, "条码",
                 "条码已被商品 " + owner->second + " 占用：" + code);
      valid = false;
    } else if (const auto duplicate = seen_barcode.find(code); duplicate != seen_barcode.end()) {
      reject_row(issues, plan.row, "条码",
                 "与第 " + std::to_string(duplicate->second) + " 行重复：" + code);
      valid = false;
    } else {
      seen_barcode.emplace(code, plan.row);
      codes.push_back(code);
    }
  }
  if (valid && !codes.empty()) {
    plan.has_barcode = true;
    plan.barcodes = std::move(codes);
  }
}

void validate_item_row(const SheetRow& sheet_row, const ColumnMap& columns,
                       const ItemByCode& by_code, const UnitLookup& units,
                       const CategoryLookup& categories,
                       const std::unordered_map<std::string, std::string>& barcode_owner,
                       std::unordered_map<std::string, int>& seen,
                       std::unordered_map<std::string, int>& seen_barcode, ItemPlan& plan,
                       std::vector<ImportIssue>& issues) {
  validate_code(plan, by_code, seen, issues, "商品编码");
  validate_item_name(columns.cell(sheet_row, "商品名称"), plan, issues);
  const std::string spec = columns.cell(sheet_row, "规格");
  if (!spec.empty()) {
    plan.has_spec = true;
    plan.spec = spec;
  }
  validate_item_unit(columns.cell(sheet_row, "计量单位"), units, plan, issues);
  apply_status(columns.cell(sheet_row, "启用"), plan.row, plan.has_status, plan.status, issues);
  validate_item_category(columns.cell(sheet_row, "分类路径"), categories, plan, issues);
  validate_item_barcodes(columns.cell(sheet_row, "条码"), plan, barcode_owner, seen_barcode,
                         issues);
  validate_item_tax(columns.cell(sheet_row, "税率%"), plan, issues);
}

void validate_partner_row(const SheetRow& sheet_row, const ColumnMap& columns,
                          const std::unordered_map<std::string, PartnerRecord const*>& by_code,
                          const std::string& label, std::unordered_map<std::string, int>& seen,
                          PartnerPlan& plan, std::vector<ImportIssue>& issues) {
  validate_code(plan, by_code, seen, issues);
  const std::string name = columns.cell(sheet_row, "名称");
  if (name.empty()) {
    if (plan.current == nullptr) reject_row(issues, plan.row, "名称", "新增" + label + "时不能为空");
  } else {
    plan.has_name = true;
    plan.name = name;
  }
  set_optional_text(columns.cell(sheet_row, "联系人"), plan.has_contact, plan.contact);
  set_optional_text(columns.cell(sheet_row, "电话"), plan.has_phone, plan.phone);
  set_optional_text(columns.cell(sheet_row, "税号"), plan.has_tax_no, plan.tax_no);
  const std::string credit = columns.cell(sheet_row, "信用额度（元）");
  if (!credit.empty()) {
    std::int64_t cents = 0;
    if (!parse_money_cents(credit, &cents)) {
      reject_row(issues, plan.row, "信用额度（元）", "应为不小于 0 的金额，最多两位小数");
    } else {
      plan.has_credit = true;
      plan.credit_limit_cents = cents;
    }
  }
  set_optional_text(columns.cell(sheet_row, "地址"), plan.has_address, plan.address);
  apply_status(columns.cell(sheet_row, "启用"), plan.row, plan.has_status, plan.status, issues);
  if (plan.current != nullptr) {
    const auto found = by_code.find(plan.code);
    if (found != by_code.end()) plan.current_credit_limit_cents = found->second->credit_limit_cents;
  }
}

}  // namespace

std::vector<ItemPlan> validate_items(const SheetTable& table, const ColumnMap& columns,
                                     const std::vector<ItemRecord>& records,
                                     const UnitLookup& units, const CategoryLookup& categories,
                                     std::vector<ImportIssue>& issues) {
  std::unordered_map<std::string, std::string> barcode_owner;
  const ItemByCode by_code = item_index(records, barcode_owner);
  std::unordered_map<std::string, int> seen;
  std::unordered_map<std::string, int> seen_barcode;
  std::vector<ItemPlan> plans;
  for (const auto& sheet_row : table.rows) {
    ItemPlan plan;
    plan.row = sheet_row.number;
    plan.code = columns.cell(sheet_row, "商品编码");
    validate_item_row(sheet_row, columns, by_code, units, categories, barcode_owner, seen,
                      seen_barcode, plan, issues);
    plans.push_back(std::move(plan));
  }
  return plans;
}

std::vector<PartnerPlan> validate_partners(
    const SheetTable& table, const ColumnMap& columns,
    const std::vector<PartnerRecord>& records, std::vector<ImportIssue>& issues,
    const std::string& label) {
  std::unordered_map<std::string, PartnerRecord const*> by_code;
  for (const auto& record : records) by_code.emplace(record.row.code, &record);
  std::unordered_map<std::string, int> seen;
  std::vector<PartnerPlan> plans;
  for (const auto& sheet_row : table.rows) {
    PartnerPlan plan;
    plan.row = sheet_row.number;
    plan.code = columns.cell(sheet_row, "编码");
    validate_partner_row(sheet_row, columns, by_code, label, seen, plan, issues);
    plans.push_back(std::move(plan));
  }
  return plans;
}

}  // namespace xiaotu::masterdata_internal
