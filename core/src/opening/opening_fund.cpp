#include "opening/opening_internal.h"

#include "xiaotu/audit.h"
#include "xiaotu/crud.h"

namespace xiaotu::opening_internal {
namespace {

struct FundValidation {
  std::vector<OpeningIssue> issues;
  std::vector<FundUpdate> updates;
};

void validate_fund_row(const SheetRow& sheet_row, const ColumnMap& columns,
                       const std::unordered_map<std::string, AccountRef>& accounts,
                       std::unordered_map<std::string, int>& seen, FundValidation& result) {
  const std::string code = trimmed(columns.cell(sheet_row, "账户编码"));
  const std::string amount_text = trimmed(columns.cell(sheet_row, "期初余额（元）"));
  const auto account = accounts.find(code);
  if (account == accounts.end()) {
    reject(result.issues, sheet_row.number, "账户编码", "资金账户不存在或已删除：" + code);
    return;
  }
  std::int64_t amount = 0;
  if (!parse_signed_money(amount_text, &amount)) {
    reject(result.issues, sheet_row.number, "期初余额（元）", "应为金额，最多两位小数，可为负");
    return;
  }
  if (const auto duplicate = seen.find(code); duplicate != seen.end()) {
    reject(result.issues, sheet_row.number, "账户编码",
           "与第 " + std::to_string(duplicate->second) + " 行重复");
    return;
  }
  seen.emplace(code, sheet_row.number);
  result.updates.push_back({account->second.id, amount});
}

FundValidation validate_fund(Db& db, const SheetTable& table, const ColumnMap& columns) {
  FundValidation result;
  std::unordered_map<std::string, int> seen;
  db.read([&](Conn& conn) {
    const std::string blocker = business_blocker(conn, OpeningKind::Fund);
    if (!blocker.empty()) {
      reject(result.issues, 1, "资金账户期初",
             blocker + "；如需重来请清空数据目录重建后再导入");
      return;
    }
    const auto accounts = load_accounts(conn);
    for (const auto& sheet_row : table.rows) {
      validate_fund_row(sheet_row, columns, accounts, seen, result);
    }
  });
  return result;
}

void write_fund(Db& db, const std::vector<FundUpdate>& updates, std::string_view filename,
                OpeningReport& report) {
  const std::string name = default_filename(filename, "资金账户期初.xlsx");
  db.write([&](Conn& conn) {
    const AuditStamp stamp = audit_stamp();
    for (const auto& update : updates) {
      Stmt stmt(conn,
                "UPDATE fund_account SET opening_cents = ?, updated_at = ?, updated_by = ?"
                " WHERE id = ? AND is_deleted = 0;");
      stmt.bind(1, update.second)
          .bind(2, stamp.at)
          .bind(3, stamp.by)
          .bind(4, update.first)
          .run();
      ++report.inserted;
    }
    audit_write(conn, "import", "opening_fund", 0, name,
                "资金账户期初导入 " + std::to_string(report.inserted) + " 个账户");
  });
}

}  // namespace

OpeningReport import_fund(Db& db, const SheetTable& table, const ColumnMap& columns,
                          std::string_view filename,
                          const std::filesystem::path& backup_dir) {
  OpeningReport report;
  auto validated = validate_fund(db, table, columns);
  if (!validated.issues.empty()) {
    report.issues = std::move(validated.issues);
    return report;
  }
  report.backup = backup_before_import(db, OpeningKind::Fund, backup_dir);
  write_fund(db, validated.updates, filename, report);
  return report;
}

}  // namespace xiaotu::opening_internal
