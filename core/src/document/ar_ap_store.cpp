// 审核生成往来台账，以及反审核时的核销拦截与作废。

#include "ar_ap_store.h"

#include <cstdint>
#include <string>

#include "xiaotu/audit.h"
#include "xiaotu/crud.h"
#include "xiaotu/db.h"
#include "xiaotu/ids.h"

namespace xiaotu::document_internal::ar_ap_store {

// 审核时生成往来台账：销售应收、采购应付，退货为负数（红字）。
void insert_ar_ap_entry(Conn& conn, const DocumentDefinition& definition, const DocInput& input,
                        const ValidatedDoc& validated, std::int64_t doc_id,
                        const std::string& doc_no) {
  const std::int64_t amount =
      definition.finance_red ? -validated.total_amount : validated.total_amount;
  const std::string partner_key = validated.partner_key;
  Stmt stmt(conn, "INSERT INTO ar_ap_entry (id, doc_id, doc_no, doc_type, direction, partner_id,"
                  " partner_name, partner_key, biz_date, due_date, amount_cents, settled_cents,"
                  " status, created_at, created_by)"
                  " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 0, 'OPEN', ?, ?);");
  stmt.bind(1, next_id())
      .bind(2, doc_id)
      .bind(3, doc_no)
      .bind(4, definition.doc_type)
      .bind(5, static_cast<std::int64_t>(definition.finance_direction))
      .bind(6, input.partner_id)
      .bind(7, validated.partner)
      .bind(8, partner_key)
      .bind(9, validated.doc_date)
      .bind(10, validated.doc_date)
      .bind(11, amount)
      .bind(12, audit_stamp().at)
      .bind(13, audit_stamp().by)
      .run();
}

// 反审核：已核销必须拦截；未核销则作废台账，不物理删除。
bool find_open_ar_ap_entry(Conn& conn, std::int64_t doc_id, std::int64_t& entry_id,
                           std::int64_t& settled) {
  entry_id = 0;
  settled = 0;
  Stmt query(conn, "SELECT id, settled_cents FROM ar_ap_entry"
                   " WHERE doc_id = ? AND status <> 'VOIDED' LIMIT 1;");
  query.bind(1, doc_id);
  if (!query.step())
    return false;
  entry_id = query.i64(0);
  settled = query.i64(1);
  return true;
}

void mark_ar_ap_voided(Conn& conn, std::int64_t entry_id) {
  Stmt update(conn, "UPDATE ar_ap_entry SET status = 'VOIDED' WHERE id = ?;");
  update.bind(1, entry_id).run();
}

} // namespace xiaotu::document_internal::ar_ap_store
