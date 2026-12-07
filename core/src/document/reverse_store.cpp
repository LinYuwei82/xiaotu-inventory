// 反审核表头、原流水读取、红字流水写入与状态作废。

#include "reverse_store.h"

#include <cstdint>
#include <string>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/error.h"
#include "xiaotu/ids.h"

namespace xiaotu::document_internal::reverse_store {

void read_reverse_header(Conn& conn, std::int64_t doc_id, DocHeaderState& state) {
  Stmt header(conn, "SELECT doc_type, status, doc_no, version FROM doc_header WHERE id = ?;");
  header.bind(1, doc_id);
  if (!header.step()) {
    throw AppError("NOT_FOUND", "单据不存在");
  }
  state.doc_type = header.text(0);
  state.status = header.text(1);
  state.doc_no = header.text(2);
  state.version = header.i64(3);
}

std::vector<LedgerRow> load_ledger_rows(Conn& conn, std::int64_t doc_id,
                                        const std::string& doc_type) {
  std::vector<LedgerRow> rows;
  Stmt ledger(conn,
              "SELECT doc_line_id, item_id, qty, amount_cents, warehouse_id, biz_type"
              " FROM stock_ledger WHERE doc_id = ? AND biz_type IN (?, ? || '_IN', ? || '_OUT');");
  ledger.bind(1, doc_id).bind(2, doc_type).bind(3, doc_type).bind(4, doc_type);
  while (ledger.step()) {
    rows.push_back(LedgerRow{ledger.i64(0), ledger.i64(1), ledger.i64(2), ledger.i64(3),
                             ledger.i64(4), ledger.text(5)});
  }
  return rows;
}

void insert_reverse_ledger(Conn& conn, std::int64_t doc_id, const LedgerRow& row,
                           const std::string& biz_type) {
  Stmt ledger(conn, "INSERT INTO stock_ledger (id, doc_id, doc_line_id, biz_type, biz_time,"
                    " warehouse_id, item_id, qty, amount_cents, created_at)"
                    " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
  ledger.bind(1, next_id())
      .bind(2, doc_id)
      .bind(3, row.line_id)
      .bind(4, biz_type)
      .bind(5, now_text())
      .bind(6, row.warehouse_id)
      .bind(7, row.item_id)
      .bind(8, -row.qty)
      .bind(9, -row.amount)
      .bind(10, now_text())
      .run();
}

void void_header(Conn& conn, std::int64_t doc_id, std::int64_t expected_version) {
  const std::string guard = expected_version >= 0 ? " AND version = ?" : "";
  Stmt update(conn, "UPDATE doc_header SET status = 'VOIDED', version = version + 1 WHERE id = ?" +
                        guard + ";");
  update.bind(1, doc_id);
  if (expected_version >= 0) {
    update.bind(2, expected_version);
  }
  update.run();
  if (conn.changes() == 0) {
    throw AppError("VERSION_CONFLICT", "单据已被他人修改，请刷新后重试");
  }
}

} // namespace xiaotu::document_internal::reverse_store
