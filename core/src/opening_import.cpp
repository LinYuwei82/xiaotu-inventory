#include "xiaotu/opening_import.h"

#include <string_view>
#include <vector>

#include "opening/opening_internal.h"
#include "xiaotu/error.h"
#include "xiaotu/masterdata_io.h"
#include "xiaotu/xlsx_reader.h"

namespace xiaotu {
namespace {

SheetTable read_opening_table(std::string_view bytes) {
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

ColumnMap opening_columns_map(const SheetTable& table, OpeningKind kind) {
  const std::vector<std::string> known = opening_columns(kind);
  std::vector<std::string> required = known;
  if (kind == OpeningKind::Receivable || kind == OpeningKind::Payable) {
    required = {known[0], known[1], known[2]};  // 到期日期可留空
  }
  return map_columns(table.header, known, required);
}

}  // namespace

OpeningReport import_opening(Db& db, OpeningKind kind, std::string_view bytes,
                             std::string_view filename,
                             const std::filesystem::path& backup_dir) {
  const SheetTable table = read_opening_table(bytes);
  const ColumnMap columns = opening_columns_map(table, kind);
  switch (kind) {
    case OpeningKind::Stock:
      return opening_internal::import_stock(db, table, columns, filename, backup_dir);
    case OpeningKind::Receivable:
    case OpeningKind::Payable:
      return opening_internal::import_receivable_payable(db, kind, table, columns, filename,
                                                         backup_dir);
    case OpeningKind::Fund:
      return opening_internal::import_fund(db, table, columns, filename, backup_dir);
  }
  return {};
}

}  // namespace xiaotu
