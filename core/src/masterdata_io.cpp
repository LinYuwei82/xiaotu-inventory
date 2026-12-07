#include "xiaotu/masterdata_io.h"

#include <string_view>
#include <vector>

#include "masterdata/masterdata_internal.h"
#include "xiaotu/error.h"
#include "xiaotu/xlsx_reader.h"

namespace xiaotu {
namespace {

using namespace masterdata_internal;

SheetTable read_import_table(std::string_view bytes) {
  if (bytes.empty()) throw AppError("IMPORT_INVALID", "请选择要导入的 .xlsx 文件");
  if (bytes.size() > kImportMaxBytes) {
    throw AppError("IMPORT_TOO_LARGE", "文件超过 5MB 上限，请分批导入");
  }
  SheetTable table = read_first_sheet(bytes);
  if (static_cast<int>(table.rows.size()) > kImportMaxRows) {
    throw AppError("IMPORT_TOO_LARGE", "单次最多导入 5000 行，请分批导入");
  }
  return table;
}

ImportReport import_items(Db& db, const SheetTable& table, const ColumnMap& columns,
                          std::string_view filename,
                          const std::filesystem::path& backup_dir) {
  ImportReport report;
  const auto records = load_items(db);
  const UnitLookup units = load_units(db);
  const CategoryLookup categories = load_categories(db);
  const auto plans = validate_items(table, columns, records, units, categories, report.issues);
  if (!report.ok()) return report;
  report.outcome.backup = backup_before_import(db, MasterKind::Item, backup_dir);
  execute_item_import(db, plans, filename, report.outcome);
  return report;
}

ImportReport import_partners(Db& db, MasterKind kind, const SheetTable& table,
                             const ColumnMap& columns, std::string_view filename,
                             const std::filesystem::path& backup_dir) {
  ImportReport report;
  const char* table_name = kind == MasterKind::Supplier ? "supplier" : "customer";
  const auto records = load_partners(db, table_name, kind == MasterKind::Customer);
  const auto plans =
      validate_partners(table, columns, records, report.issues, master_label(kind));
  if (!report.ok()) return report;
  report.outcome.backup = backup_before_import(db, kind, backup_dir);
  execute_partner_import(db, kind, plans, filename, report.outcome);
  return report;
}

}  // namespace

ImportReport import_master(Db& db, MasterKind kind, std::string_view bytes,
                           std::string_view filename,
                           const std::filesystem::path& backup_dir) {
  const SheetTable table = read_import_table(bytes);
  const ColumnMap columns =
      map_columns(table.header, master_columns(kind), master_required_columns(kind));
  if (kind == MasterKind::Item) {
    return import_items(db, table, columns, filename, backup_dir);
  }
  return import_partners(db, kind, table, columns, filename, backup_dir);
}

}  // namespace xiaotu
