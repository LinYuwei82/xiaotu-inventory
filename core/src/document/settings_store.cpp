// 单据成本口径与负库存开关；缺失或脏值沿用原默认行为。

#include "settings_store.h"

#include <string>

#include "xiaotu/db.h"

namespace xiaotu::document_internal::settings_store {

bool cost_basis_is_net(Conn& conn) {
  Stmt stmt(conn, "SELECT value FROM app_setting WHERE key = 'cost_basis';");
  return stmt.step() && stmt.text(0) == "NET";
}

bool allow_negative_stock(Conn& conn) {
  Stmt stmt(conn, "SELECT value FROM app_setting WHERE key = 'allow_negative_stock';");
  return stmt.step() && stmt.text(0) == "1";
}

} // namespace xiaotu::document_internal::settings_store
