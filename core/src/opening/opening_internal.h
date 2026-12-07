#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/document.h"
#include "xiaotu/opening_import.h"
#include "xiaotu/xlsx_reader.h"

namespace xiaotu::opening_internal {

struct WarehouseRef {
  std::int64_t id = 0;
  std::string name;
};

struct ItemRef {
  std::int64_t id = 0;
  int decimals = 4;
};

struct PartnerRef {
  std::int64_t id = 0;
  std::string name;
};

struct AccountRef {
  std::int64_t id = 0;
};

struct ArApEntry {
  std::int64_t partner_id = 0;
  std::string partner_name;
  std::int64_t amount_cents = 0;
  std::string biz_date;
  std::string due_date;
};

using StockBatch = std::pair<std::int64_t, std::vector<DocLineInput>>;
using FundUpdate = std::pair<std::int64_t, std::int64_t>;

void reject(std::vector<OpeningIssue>& issues, int row, std::string column,
            std::string reason);
std::string trimmed(const std::string& value);
bool parse_signed_money(const std::string& text, std::int64_t* cents);
bool valid_date(const std::string& text);
std::string today_text();

std::unordered_map<std::string, WarehouseRef> load_warehouses(Conn& conn);
std::unordered_map<std::string, ItemRef> load_items(Conn& conn);
std::unordered_map<std::string, PartnerRef> load_partners(Conn& conn, const char* table);
std::unordered_map<std::string, AccountRef> load_accounts(Conn& conn);

std::string business_blocker(Conn& conn, OpeningKind kind);
std::string backup_before_import(Db& db, OpeningKind kind,
                                 const std::filesystem::path& backup_dir);
std::string default_filename(std::string_view filename, std::string_view fallback);

OpeningReport import_stock(Db& db, const SheetTable& table, const ColumnMap& columns,
                           std::string_view filename,
                           const std::filesystem::path& backup_dir);
OpeningReport import_receivable_payable(Db& db, OpeningKind kind, const SheetTable& table,
                                        const ColumnMap& columns, std::string_view filename,
                                        const std::filesystem::path& backup_dir);
OpeningReport import_fund(Db& db, const SheetTable& table, const ColumnMap& columns,
                          std::string_view filename,
                          const std::filesystem::path& backup_dir);

}  // namespace xiaotu::opening_internal
