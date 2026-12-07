#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/gen/item_dao.h"
#include "xiaotu/gen/supplier_dao.h"
#include "xiaotu/gen/unit_dao.h"
#include "xiaotu/item_category.h"
#include "xiaotu/masterdata_io.h"
#include "xiaotu/xlsx_reader.h"

namespace xiaotu::masterdata_internal {

struct ItemRecord {
  gen::ItemRow row;
  bool deleted = false;
  std::vector<std::string> barcodes;  // 主码在前
};

struct PartnerRecord {
  gen::SupplierRow row;
  bool deleted = false;
  std::string tax_no;
  std::int64_t credit_limit_cents = 0;
};

struct UnitLookup {
  std::vector<gen::UnitRow> units;
  std::unordered_map<std::string, std::vector<std::size_t>> by_name;
  std::unordered_map<std::string, std::vector<std::size_t>> by_code;

  std::string resolve(const std::string& text, std::int64_t* id) const;
};

// 分类路径按「父/子/孙」显示名匹配；导入时整批先解析，路径不存在直接拒绝。
struct CategoryLookup {
  std::vector<ItemCategoryRow> rows;
  std::vector<std::string> names;
  std::unordered_map<std::string, std::int64_t> by_name;

  std::string resolve(const std::string& text, std::int64_t* id) const;
};

struct ItemPlan {
  int row = 1;
  std::string code;
  const gen::ItemRow* current = nullptr;
  bool has_name = false;
  std::string name;
  bool has_spec = false;
  std::string spec;
  bool has_unit = false;
  std::int64_t unit_id = 0;
  std::string unit_name;
  bool has_category = false;
  std::int64_t category_id = 0;
  bool has_barcode = false;
  std::vector<std::string> barcodes;  // 主码在前
  bool has_tax = false;
  std::int64_t tax_rate_bp = 0;
  bool has_status = false;
  bool status = true;
};

struct PartnerPlan {
  int row = 1;
  std::string code;
  const gen::SupplierRow* current = nullptr;
  bool has_name = false;
  std::string name;
  bool has_contact = false;
  std::string contact;
  bool has_phone = false;
  std::string phone;
  bool has_tax_no = false;
  std::string tax_no;
  bool has_credit = false;
  std::int64_t credit_limit_cents = 0;
  std::int64_t current_credit_limit_cents = 0;
  bool has_address = false;
  std::string address;
  bool has_status = false;
  bool status = true;
};

struct BoolCell {
  bool present = false;
  bool value = false;
  bool valid = true;
};

std::vector<ItemRecord> load_items(Db& db);
std::vector<PartnerRecord> load_partners(Db& db, const char* table, bool with_credit);
UnitLookup load_units(Db& db);
CategoryLookup load_categories(Db& db);

BoolCell parse_bool(const std::string& text);
bool parse_tax_bp(const std::string& text, std::int64_t* bp);
bool parse_money_cents(const std::string& text, std::int64_t* cents);
std::string format_scaled_2(std::int64_t value);
std::string safe_filename(std::string_view filename);

void reject_row(std::vector<ImportIssue>& issues, int row, std::string column,
                std::string reason);
void set_optional_text(const std::string& cell, bool& present, std::string& target);
void apply_status(const std::string& cell, int row, bool& present, bool& status,
                  std::vector<ImportIssue>& issues);

template <typename Plan, typename Record>
void validate_code(Plan& plan,
                   const std::unordered_map<std::string, Record const*>& by_code,
                   std::unordered_map<std::string, int>& seen,
                   std::vector<ImportIssue>& issues, std::string_view code_column = "编码") {
  if (plan.code.empty()) {
    reject_row(issues, plan.row, std::string(code_column), "不能为空");
    return;
  }
  if (const auto duplicate = seen.find(plan.code); duplicate != seen.end()) {
    reject_row(issues, plan.row, std::string(code_column),
               "与第 " + std::to_string(duplicate->second) + " 行重复");
    return;
  }
  seen.emplace(plan.code, plan.row);
  const auto found = by_code.find(plan.code);
  if (found == by_code.end()) return;
  if (found->second->deleted) {
    reject_row(issues, plan.row, std::string(code_column),
               "编码已被已删除的档案占用，请改用其它编码");
    return;
  }
  plan.current = &found->second->row;
}

std::vector<ItemPlan> validate_items(const SheetTable& table, const ColumnMap& columns,
                                     const std::vector<ItemRecord>& records,
                                     const UnitLookup& units, const CategoryLookup& categories,
                                     std::vector<ImportIssue>& issues);
std::vector<PartnerPlan> validate_partners(const SheetTable& table, const ColumnMap& columns,
                                           const std::vector<PartnerRecord>& records,
                                           std::vector<ImportIssue>& issues,
                                           const std::string& label);

std::string backup_before_import(Db& db, MasterKind kind,
                                 const std::filesystem::path& backup_dir);
void execute_item_import(Db& db, const std::vector<ItemPlan>& plans,
                         std::string_view filename, ImportOutcome& outcome);
void execute_partner_import(Db& db, MasterKind kind, const std::vector<PartnerPlan>& plans,
                            std::string_view filename, ImportOutcome& outcome);

}  // namespace xiaotu::masterdata_internal
