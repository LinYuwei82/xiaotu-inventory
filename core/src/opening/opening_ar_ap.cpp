#include "opening/opening_internal.h"

#include "xiaotu/audit.h"
#include "xiaotu/crud.h"
#include "xiaotu/ids.h"
#include "xiaotu/partner_resolve.h"

namespace xiaotu::opening_internal {
namespace {

struct ArApValidation {
  std::vector<OpeningIssue> issues;
  std::vector<ArApEntry> entries;
};

void validate_ar_ap_row(const SheetRow& sheet_row, const ColumnMap& columns,
                        bool receivable, const char* code_column,
                        const std::unordered_map<std::string, PartnerRef>& partners,
                        ArApValidation& result) {
  const std::string code = trimmed(columns.cell(sheet_row, code_column));
  const std::string amount_text = trimmed(columns.cell(sheet_row, "金额（元）"));
  const std::string biz_date = trimmed(columns.cell(sheet_row, "业务日期"));
  const std::string due_date = trimmed(columns.cell(sheet_row, "到期日期"));
  const auto partner = partners.find(code);
  if (partner == partners.end()) {
    reject(result.issues, sheet_row.number, code_column,
           std::string(receivable ? "客户" : "供应商") + "不存在或已删除：" + code);
    return;
  }
  std::int64_t amount = 0;
  if (!parse_signed_money(amount_text, &amount) || amount <= 0) {
    reject(result.issues, sheet_row.number, "金额（元）", "应为大于 0 的金额，最多两位小数");
    return;
  }
  if (!valid_date(biz_date)) {
    reject(result.issues, sheet_row.number, "业务日期", "应为 YYYY-MM-DD");
    return;
  }
  if (!due_date.empty() && !valid_date(due_date)) {
    reject(result.issues, sheet_row.number, "到期日期", "应为 YYYY-MM-DD，可留空");
    return;
  }
  result.entries.push_back(
      ArApEntry{partner->second.id, partner->second.name, amount, biz_date, due_date});
}

ArApValidation validate_ar_ap(Db& db, OpeningKind kind, const SheetTable& table,
                              const ColumnMap& columns, const char* code_column) {
  ArApValidation result;
  const bool receivable = kind == OpeningKind::Receivable;
  db.read([&](Conn& conn) {
    const std::string blocker = business_blocker(conn, kind);
    if (!blocker.empty()) {
      reject(result.issues, 1, "期初", blocker + "；如需重来请清空数据目录重建后再导入");
      return;
    }
    const auto partners = load_partners(conn, receivable ? "customer" : "supplier");
    for (const auto& sheet_row : table.rows) {
      validate_ar_ap_row(sheet_row, columns, receivable, code_column, partners, result);
    }
  });
  return result;
}

void insert_ar_ap_entry(Conn& conn, const ArApEntry& entry, bool receivable,
                        const AuditStamp& stamp) {
  const std::int64_t id = next_id();
  const std::string doc_no = std::string(receivable ? "期初应收-" : "期初应付-") +
                             std::to_string(id);
  Stmt stmt(conn,
            "INSERT INTO ar_ap_entry (id, doc_id, doc_no, doc_type, direction, partner_id,"
            " partner_name, partner_key, biz_date, due_date, amount_cents, settled_cents,"
            " status, created_at, created_by, opening)"
            " VALUES (?, 0, ?, ?, ?, ?, ?, ?, ?, ?, ?, 0, 'OPEN', ?, ?, 1);");
  stmt.bind(1, id)
      .bind(2, doc_no)
      .bind(3, receivable ? "OPENING_AR" : "OPENING_AP")
      .bind(4, static_cast<std::int64_t>(receivable ? 1 : -1))
      .bind(5, entry.partner_id)
      .bind(6, entry.partner_name)
      .bind(7, partner_key_for_archive(
                   conn, receivable ? PartnerSide::Customer : PartnerSide::Supplier,
                   entry.partner_id, entry.partner_name, true))
      .bind(8, entry.biz_date)
      .bind(9, entry.due_date)
      .bind(10, entry.amount_cents)
      .bind(11, stamp.at)
      .bind(12, stamp.by)
      .run();
}

void write_ar_ap(Db& db, OpeningKind kind, const std::vector<ArApEntry>& entries,
                 std::string_view filename, OpeningReport& report) {
  const bool receivable = kind == OpeningKind::Receivable;
  const std::string name = default_filename(filename, "期初.xlsx");
  db.write([&](Conn& conn) {
    const AuditStamp stamp = audit_stamp();
    for (const auto& entry : entries) {
      insert_ar_ap_entry(conn, entry, receivable, stamp);
      ++report.inserted;
    }
    audit_write(conn, "import", receivable ? "opening_receivable" : "opening_payable", 0, name,
                (receivable ? "应收" : "应付") + std::string("期初导入 ") +
                    std::to_string(report.inserted) + " 条");
  });
}

}  // namespace

OpeningReport import_receivable_payable(Db& db, OpeningKind kind, const SheetTable& table,
                                        const ColumnMap& columns, std::string_view filename,
                                        const std::filesystem::path& backup_dir) {
  OpeningReport report;
  const bool receivable = kind == OpeningKind::Receivable;
  const char* code_column = receivable ? "客户编码" : "供应商编码";
  auto validated = validate_ar_ap(db, kind, table, columns, code_column);
  if (!validated.issues.empty()) {
    report.issues = std::move(validated.issues);
    return report;
  }
  report.backup = backup_before_import(db, kind, backup_dir);
  write_ar_ap(db, kind, validated.entries, filename, report);
  return report;
}

}  // namespace xiaotu::opening_internal
