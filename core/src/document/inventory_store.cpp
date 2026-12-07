// 库存结存、流水与出库可用量校验。所有调用方必须持有当前写事务。

#include "inventory_store.h"

#include "archive_store.h"
#include "settings_store.h"

#include <cstdint>
#include <string>

#include "xiaotu/db.h"
#include "xiaotu/error.h"
#include "xiaotu/ids.h"
#include "xiaotu/qty.h"

namespace xiaotu::document_internal::inventory_store {

BalanceState read_balance(Conn& conn, std::int64_t warehouse_id, std::int64_t item_id) {
  BalanceState state;
  Stmt balance(
      conn, "SELECT qty, amount_cents FROM stock_balance WHERE warehouse_id = ? AND item_id = ?;");
  balance.bind(1, warehouse_id).bind(2, item_id);
  if (balance.step()) {
    state.qty = balance.i64(0);
    state.amount = balance.i64(1);
  }
  return state;
}

// 所有结存写入的唯一出口：同一事务内先算后写，数量或金额为负直接拒绝。
// 正常出库/反审核仍由 ensure_available / REVERSE_WOULD_NEGATIVE 给出更具体的
// 提示；这里是最后的兜底，覆盖盘点、成本调整和将来新增的写入路径。
// 负库存开关：按 app_setting 的显式 '1' 放行数量为负；任何其他值都按拒绝处理。
void apply_balance_delta(Conn& conn, std::int64_t warehouse_id, std::int64_t item_id,
                         std::int64_t delta_qty, std::int64_t delta_amount) {
  const BalanceState current = read_balance(conn, warehouse_id, item_id);
  const std::int64_t next_qty = current.qty + delta_qty;
  const std::int64_t next_amount = current.amount + delta_amount;
  // 数量为负是否允许由系统参数决定；金额为负始终拒绝（负库存只放行数量）。
  if ((next_qty < 0 && !settings_store::allow_negative_stock(conn)) || next_amount < 0) {
    std::string code;
    std::string name;
    archive_store::item_code_name(conn, item_id, code, name);
    const std::string label = code + " " + name;
    if (next_qty < 0) {
      throw AppError("STOCK_WOULD_NEGATIVE", "结存数量不能为负：" + label + " 当前结存 " +
                                                 qty_text(current.qty) + "，本次变动 " +
                                                 qty_text(delta_qty));
    }
    throw AppError("STOCK_WOULD_NEGATIVE", "结存金额不能为负：" + label + " 当前结存 " +
                                               std::to_string(current.amount) + " 分，本次变动 " +
                                               std::to_string(delta_amount) + " 分");
  }

  // 写最终值而不是 `qty = qty + ?`：BEFORE INSERT 触发器在 UPSERT 冲突判定前
  // 就会看到待插入的负数增量，增量写法会被误伤。这里已持有写事务，先算后写无竞态。
  Stmt update(conn, "UPDATE stock_balance SET qty = ?, amount_cents = ?, updated_at = ?"
                    " WHERE warehouse_id = ? AND item_id = ?;");
  update.bind(1, next_qty)
      .bind(2, next_amount)
      .bind(3, now_text())
      .bind(4, warehouse_id)
      .bind(5, item_id)
      .run();
  if (conn.changes() == 0) {
    Stmt insert(conn,
                "INSERT INTO stock_balance (warehouse_id, item_id, qty, amount_cents, updated_at)"
                " VALUES (?, ?, ?, ?, ?);");
    insert.bind(1, warehouse_id)
        .bind(2, item_id)
        .bind(3, next_qty)
        .bind(4, next_amount)
        .bind(5, now_text())
        .run();
  }
}

// 追加流水并同步结存；调用方必须处于同一个写事务内。
void write_move(Conn& conn, const std::string& biz_type, std::int64_t doc_id, std::int64_t line_id,
                std::int64_t warehouse_id, std::int64_t item_id, const std::string& biz_time,
                std::int64_t delta_qty, std::int64_t delta_amount) {
  Stmt ledger(conn, "INSERT INTO stock_ledger (id, doc_id, doc_line_id, biz_type, biz_time,"
                    " warehouse_id, item_id, qty, amount_cents, created_at)"
                    " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
  ledger.bind(1, next_id())
      .bind(2, doc_id)
      .bind(3, line_id)
      .bind(4, biz_type)
      .bind(5, biz_time)
      .bind(6, warehouse_id)
      .bind(7, item_id)
      .bind(8, delta_qty)
      .bind(9, delta_amount)
      .bind(10, now_text())
      .run();

  apply_balance_delta(conn, warehouse_id, item_id, delta_qty, delta_amount);
}

// 出库/调拨前校验可用数量：不足则整单事务回滚，不会出现半途扣减或负数结存。
void ensure_available(Conn& conn, std::int64_t warehouse_id, std::int64_t item_id,
                      std::int64_t need) {
  const BalanceState balance = read_balance(conn, warehouse_id, item_id);
  if (balance.qty >= need) {
    return;
  }
  std::string code;
  std::string name;
  archive_store::item_code_name(conn, item_id, code, name);
  throw AppError("STOCK_INSUFFICIENT", "库存不足：" + code + " " + name + " 可用 " +
                                           qty_text(balance.qty) + "，需出库 " + qty_text(need));
}

} // namespace xiaotu::document_internal::inventory_store
