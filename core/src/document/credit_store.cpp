// 客户信用额度及合并伙伴的未结应收占用查询。

#include "credit_store.h"

#include <cstdint>

#include "xiaotu/db.h"

namespace xiaotu::document_internal::credit_store {

std::int64_t credit_limit_for_partner(Conn& conn, std::int64_t partner_id, bool& found) {
  found = false;
  Stmt stmt(conn, "SELECT credit_limit_cents FROM partner WHERE id = ?;");
  stmt.bind(1, partner_id);
  if (!stmt.step())
    return 0;
  found = true;
  return stmt.i64(0);
}

std::int64_t credit_limit_for_customer(Conn& conn, std::int64_t customer_id, bool& found) {
  found = false;
  Stmt stmt(conn, "SELECT credit_limit_cents FROM customer WHERE id = ? AND is_deleted = 0;");
  stmt.bind(1, customer_id);
  if (!stmt.step())
    return 0;
  found = true;
  return stmt.i64(0);
}

std::int64_t merged_open_ar_ap_cents(Conn& conn, std::int64_t seed_partner_id) {
  std::int64_t used = 0;
  Stmt stmt(conn, "WITH RECURSIVE merge_chain(id, depth) AS ("
                  " SELECT ?, 0"
                  " UNION ALL"
                  " SELECT p.id, mc.depth + 1 FROM partner p JOIN merge_chain mc"
                  " ON p.merged_into = mc.id AND mc.depth < 32)"
                  " SELECT COALESCE(SUM(amount_cents - settled_cents), 0) FROM ar_ap_entry"
                  " WHERE direction = 1 AND status IN ('OPEN', 'PARTIAL')"
                  " AND partner_id IN (SELECT id FROM merge_chain);");
  stmt.bind(1, seed_partner_id);
  if (stmt.step())
    used = stmt.i64(0);
  return used;
}

} // namespace xiaotu::document_internal::credit_store
