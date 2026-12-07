#include "opening/opening_internal.h"

#include <iterator>

#include "xiaotu/backup.h"
#include "xiaotu/error.h"
#include "xiaotu/masterdata_io.h"

namespace xiaotu {
namespace {

constexpr const char* kStockColumns[] = {"仓库编码", "商品编码", "数量", "成本单价（元）"};
constexpr const char* kReceivableColumns[] = {"客户编码", "金额（元）", "业务日期", "到期日期"};
constexpr const char* kPayableColumns[] = {"供应商编码", "金额（元）", "业务日期", "到期日期"};
constexpr const char* kFundColumns[] = {"账户编码", "期初余额（元）"};

std::int64_t scalar_count(Conn& conn, const std::string& sql) {
  Stmt stmt(conn, sql);
  return stmt.step() ? stmt.i64(0) : 0;
}

std::string ar_ap_blocker(Conn& conn, OpeningKind kind, const char* business_docs) {
  const std::int64_t direction = kind == OpeningKind::Receivable ? 1 : -1;
  if (scalar_count(conn, "SELECT COUNT(*) FROM ar_ap_entry WHERE opening = 1 AND direction = " +
                             std::to_string(direction) + ";") > 0 ||
      scalar_count(conn, "SELECT COUNT(*) FROM ar_ap_entry WHERE opening = 0;") > 0 ||
      scalar_count(conn, business_docs) > 0) {
    return "已有应收应付台账或已审核单据，不能导入应收应付期初";
  }
  return {};
}

}  // namespace

namespace opening_internal {

std::string business_blocker(Conn& conn, OpeningKind kind) {
  constexpr const char* kBusinessDocs =
      "SELECT COUNT(*) FROM doc_header WHERE status = 'APPROVED'"
      " AND NOT (doc_type = 'OTH_IN' AND biz_category = 'OPENING');";
  if (kind == OpeningKind::Stock) {
    if (scalar_count(conn, "SELECT COUNT(*) FROM stock_ledger;") > 0 ||
        scalar_count(conn, kBusinessDocs) > 0) {
      return "已有库存流水或已审核单据，不能导入库存期初";
    }
    return {};
  }
  if (kind == OpeningKind::Fund) {
    if (scalar_count(conn, "SELECT COUNT(*) FROM settlement;") > 0 ||
        scalar_count(conn,
                     "SELECT COUNT(*) FROM audit_log WHERE action = 'import'"
                     " AND entity = 'opening_fund';") > 0) {
      return "已有收付款记录或已导入过资金账户期初，不能重复导入";
    }
    return {};
  }
  return ar_ap_blocker(conn, kind, kBusinessDocs);
}

std::string backup_before_import(Db& db, OpeningKind kind,
                                 const std::filesystem::path& backup_dir) {
  try {
    const std::filesystem::path directory =
        backup_dir.empty() ? db.file().parent_path() / "backups" : backup_dir;
    return backup_database(db, directory, "pre-opening-" + opening_key(kind))
        .path.filename()
        .string();
  } catch (const AppError& error) {
    if (error.code() == "BACKUP_DIR_UNWRITABLE") {
      throw AppError("BACKUP_DIR_UNWRITABLE",
                     "导入前自动备份失败，已中止：" + std::string(error.what()));
    }
    throw AppError("BACKUP_FAILED", "导入前自动备份失败，已中止：" + std::string(error.what()));
  }
}

std::string default_filename(std::string_view filename, std::string_view fallback) {
  return filename.empty() ? std::string(fallback) : std::string(filename);
}

}  // namespace opening_internal

std::string opening_key(OpeningKind kind) {
  switch (kind) {
    case OpeningKind::Stock:
      return "stock";
    case OpeningKind::Receivable:
      return "receivable";
    case OpeningKind::Payable:
      return "payable";
    case OpeningKind::Fund:
      return "fund";
  }
  return "stock";
}

std::string opening_label(OpeningKind kind) {
  switch (kind) {
    case OpeningKind::Stock:
      return "库存期初";
    case OpeningKind::Receivable:
      return "应收期初";
    case OpeningKind::Payable:
      return "应付期初";
    case OpeningKind::Fund:
      return "资金账户期初";
  }
  return "期初";
}

std::vector<std::string> opening_columns(OpeningKind kind) {
  switch (kind) {
    case OpeningKind::Stock:
      return std::vector<std::string>(std::begin(kStockColumns), std::end(kStockColumns));
    case OpeningKind::Receivable:
      return std::vector<std::string>(std::begin(kReceivableColumns),
                                     std::end(kReceivableColumns));
    case OpeningKind::Payable:
      return std::vector<std::string>(std::begin(kPayableColumns), std::end(kPayableColumns));
    case OpeningKind::Fund:
      return std::vector<std::string>(std::begin(kFundColumns), std::end(kFundColumns));
  }
  return {};
}

std::string opening_blocker(Db& db, OpeningKind kind) {
  std::string reason;
  db.read([&](Conn& conn) { reason = opening_internal::business_blocker(conn, kind); });
  return reason;
}

}  // namespace xiaotu
