#include "backup_internal.h"

namespace xiaotu::backup_detail {

RawStmt::RawStmt(sqlite3* db, const char* sql) {
  if (sqlite3_prepare_v2(db, sql, -1, &stmt_, nullptr) != SQLITE_OK) {
    stmt_ = nullptr;
  }
}

RawStmt::~RawStmt() {
  if (stmt_ != nullptr) {
    sqlite3_finalize(stmt_);
  }
}

void RawStmt::bind_text(int index, std::string_view value) {
  sqlite3_bind_text(stmt_, index, value.data(), static_cast<int>(value.size()), SQLITE_TRANSIENT);
}

bool RawStmt::step() {
  return sqlite3_step(stmt_) == SQLITE_ROW;
}

std::int64_t RawStmt::i64(int column) const {
  return sqlite3_column_int64(stmt_, column);
}

std::string RawStmt::text(int column) const {
  const auto* data = sqlite3_column_text(stmt_, column);
  return data != nullptr ? std::string(reinterpret_cast<const char*>(data)) : std::string();
}

} // namespace xiaotu::backup_detail
