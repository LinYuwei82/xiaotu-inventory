// 单据校验与写入所需的仓库、商品、职员和往来档案查询。

#include "archive_store.h"

#include <cstdint>
#include <string>

#include "xiaotu/db.h"

namespace xiaotu::document_internal::archive_store {

bool warehouse_active(Conn& conn, std::int64_t warehouse_id) {
  Stmt warehouse(conn, "SELECT 1 FROM warehouse WHERE id = ? AND status = 1 AND is_deleted = 0;");
  warehouse.bind(1, warehouse_id);
  return warehouse.step();
}

void item_code_name(Conn& conn, std::int64_t item_id, std::string& code, std::string& name) {
  Stmt item(conn, "SELECT code, name FROM item WHERE id = ?;");
  item.bind(1, item_id);
  if (item.step()) {
    code = item.text(0);
    name = item.text(1);
  }
}

bool employee_name(Conn& conn, std::int64_t employee_id, std::string& name) {
  Stmt person(conn, "SELECT name FROM employee WHERE id = ? AND is_deleted = 0;");
  person.bind(1, employee_id);
  if (!person.step())
    return false;
  name = person.text(0);
  return true;
}

bool archive_name(Conn& conn, bool customer, std::int64_t archive_id, std::string& name) {
  const char* table = customer ? "customer" : "supplier";
  Stmt partner(conn, std::string("SELECT name FROM ") + table +
                         " WHERE id = ? AND status = 1 AND is_deleted = 0;");
  partner.bind(1, archive_id);
  if (!partner.step())
    return false;
  name = partner.text(0);
  return true;
}

bool item_active(Conn& conn, std::int64_t item_id) {
  Stmt item(conn, "SELECT 1 FROM item WHERE id = ? AND status = 1 AND is_deleted = 0;");
  item.bind(1, item_id);
  return item.step();
}

bool item_unit_decimals(Conn& conn, std::int64_t item_id, std::string& unit, int& decimals) {
  Stmt item(conn, "SELECT i.unit, COALESCE(u.qty_decimals, 0) FROM item i"
                  " LEFT JOIN unit u ON u.id = i.unit_id"
                  " WHERE i.id = ? AND i.status = 1 AND i.is_deleted = 0;");
  item.bind(1, item_id);
  if (!item.step())
    return false;
  unit = item.text(0);
  decimals = static_cast<int>(item.i64(1));
  return true;
}

std::int64_t item_default_tax_rate(Conn& conn, std::int64_t item_id) {
  Stmt stmt(conn, "SELECT tax_rate_bp FROM item WHERE id = ?;");
  stmt.bind(1, item_id);
  if (!stmt.step())
    return 0;
  return stmt.i64(0);
}

} // namespace xiaotu::document_internal::archive_store
