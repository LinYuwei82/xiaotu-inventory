#include "report_internal.h"

#include "xiaotu/db.h"
#include "xiaotu/partner_resolve.h"
#include "xiaotu/qty.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// 往来键解析的公开 API 与跨业务域共享的内部辅助定义；各域方法实现分别落在
// report_service_stock.cpp / report_service_purchase.cpp / report_service_sales.cpp /
// report_service_finance.cpp。

namespace xiaotu {
namespace {

// 键里的 id 必须是纯数字，避免把畸形键拼进 stoll 或 SQL 参数。
bool numeric_id(std::string_view text) {
  if (text.empty()) return false;
  return std::all_of(text.begin(), text.end(),
                     [](char ch) { return ch >= '0' && ch <= '9'; });
}

}  // namespace

namespace report_internal {

// 导出分批取数：每批在独立短读事务内读取，写出时不占用读连接。
constexpr std::int64_t kStreamBatchRows = 512;

// 采购报表统一取数：采购入库与采购退货都取已审核单据的明细行。
// 退货行数量、金额取负；单价保持正数（退货单价）。limit <= 0 表示不限行数。
// 回调返回 false 时立即停止；返回 false 表示中途被调用方终止。
PurchaseDetailRow map_purchase_row(Stmt& stmt) {
  PurchaseDetailRow row;
  row.date = stmt.text(0);
  row.doc_no = stmt.text(1);
  const bool is_return = stmt.text(2) == "PUR_RET";
  row.kind = is_return ? "采购退货" : "采购入库";
  row.supplier = stmt.text(3);
  row.partner_id = stmt.i64(4);
  row.item_id = stmt.i64(5);
  row.item_code = stmt.text(6);
  row.item_name = stmt.text(7);
  row.spec = stmt.text(8);
  row.unit = stmt.text(9);
  row.warehouse_name = stmt.text(10);
  const std::int64_t qty = stmt.i64(11);
  row.qty = is_return ? -qty : qty;
  row.price_cents = stmt.i64(12);
  const std::int64_t amount = stmt.i64(13);
  row.amount_cents = is_return ? -amount : amount;
  return row;
}

bool for_each_purchase_row(Conn& conn, const ReportFilter& filter, std::int64_t limit,
                           const std::function<bool(const PurchaseDetailRow&)>& sink) {
  Stmt stmt(conn,
            "SELECT h.doc_date, h.doc_no, h.doc_type,"
            " COALESCE(NULLIF(s.name, ''), NULLIF(h.customer, ''), '未指定供应商'),"
            " h.partner_id,"
            " l.item_id, i.code, i.name, i.spec, i.unit, w.name,"
            " l.qty, l.price_cents, l.amount_cents"
            " FROM doc_header h"
            " JOIN doc_line l ON l.doc_id = h.id"
            " JOIN item i ON i.id = l.item_id"
            " JOIN warehouse w ON w.id = h.warehouse_id"
            " LEFT JOIN supplier s ON s.id = h.partner_id"
            " WHERE h.doc_type IN ('PUR_IN', 'PUR_RET') AND h.status = 'APPROVED'"
            "   AND (? = '' OR h.doc_date >= ?)"
            "   AND (? = '' OR h.doc_date <= ?)"
            "   AND (? = 0 OR h.partner_id = ?)"
            "   AND (? = 0 OR l.item_id = ?)"
            "   AND (? = 0 OR h.warehouse_id = ?)"
            " ORDER BY h.doc_date, h.doc_no, l.id"
            " LIMIT ? OFFSET ?;");
  stmt.bind(1, filter.from)
      .bind(2, filter.from)
      .bind(3, filter.to)
      .bind(4, filter.to)
      .bind(5, filter.supplier_id)
      .bind(6, filter.supplier_id)
      .bind(7, filter.item_id)
      .bind(8, filter.item_id)
      .bind(9, filter.warehouse_id)
      .bind(10, filter.warehouse_id)
      .bind(11, limit <= 0 ? std::int64_t{-1} : limit)
      .bind(12, static_cast<std::int64_t>(filter.offset));
  while (stmt.step()) {
    const PurchaseDetailRow row = map_purchase_row(stmt);
    if (!sink(row)) return false;
  }
  return true;
}

std::vector<PurchaseDetailRow> load_purchase_rows(Conn& conn, const ReportFilter& filter,
                                                  std::int64_t limit) {
  std::vector<PurchaseDetailRow> rows;
  for_each_purchase_row(conn, filter, limit, [&](const PurchaseDetailRow& row) {
    rows.push_back(row);
    return true;
  });
  return rows;
}

LedgerDetailRow map_ledger_row(Stmt& stmt) {
  LedgerDetailRow row;
  row.id = stmt.i64(0);
  row.biz_time = stmt.text(1);
  row.biz_type = stmt.text(2);
  row.doc_no = stmt.text(3);
  row.doc_date = stmt.text(4);
  row.item_code = stmt.text(5);
  row.item_name = stmt.text(6);
  row.warehouse_name = stmt.text(7);
  row.qty = stmt.i64(8);
  row.amount_cents = stmt.i64(9);
  row.biz_category = stmt.text(10);
  return row;
}

SalesDetailRow map_sales_row(Stmt& stmt) {
  SalesDetailRow row;
  row.date = stmt.text(0);
  row.doc_no = stmt.text(1);
  row.customer = stmt.text(2);
  row.salesperson = stmt.text(3);
  row.item_code = stmt.text(4);
  row.item_name = stmt.text(5);
  row.spec = stmt.text(6);
  row.unit = stmt.text(7);
  row.qty = stmt.i64(8);
  row.price_cents = stmt.i64(9);
  row.amount_cents = stmt.i64(10);
  row.cost_cents = stmt.i64(11);
  return row;
}

// 均价（分/单位）= 净金额 × 10000 ÷ 净数量，整数四舍五入，不进浮点。
std::int64_t avg_price_cents(std::int64_t qty, std::int64_t amount_cents) {
  if (qty == 0) return 0;
  const std::int64_t numerator = amount_cents * kQtyScale;
  const bool negative = (numerator < 0) != (qty < 0);
  const std::int64_t abs_numerator = numerator < 0 ? -numerator : numerator;
  const std::int64_t abs_qty = qty < 0 ? -qty : qty;
  const std::int64_t quotient = (abs_numerator + abs_qty / 2) / abs_qty;
  return negative ? -quotient : quotient;
}

// 生成 IN (?, ?, ...) 里的占位符串。
std::string mark_list(std::size_t count) {
  std::string marks;
  for (std::size_t i = 0; i < count; ++i) {
    if (i != 0) marks += ", ";
    marks += "?";
  }
  return marks;
}

}  // namespace report_internal

std::string partner_key_name(Conn& conn, std::string_view partner_key) {
  const std::string key(partner_key);
  // 合并后历史键（P:/C:/S:）统一按保留档案取名；T: 或映射缺失时再回落原表。
  const std::string dimension = partner_dimension_key(conn, key);
  if (dimension.rfind("P:", 0) == 0 && numeric_id(dimension.substr(2))) {
    Stmt partner(conn, "SELECT name FROM partner WHERE id = ?;");
    partner.bind(1, std::stoll(dimension.substr(2)));
    if (partner.step()) return partner.text(0);
  }
  const char* table = nullptr;
  if (key.rfind("C:", 0) == 0) {
    table = "customer";
  } else if (key.rfind("S:", 0) == 0) {
    table = "supplier";
  } else if (key.rfind("P:", 0) == 0) {
    table = "partner";
  }
  if (table == nullptr || !numeric_id(key.substr(2))) {
    return {};
  }
  Stmt stmt(conn, std::string("SELECT name FROM ") + table + " WHERE id = ?;");
  stmt.bind(1, std::stoll(key.substr(2)));
  return stmt.step() ? stmt.text(0) : std::string{};
}

int partner_key_direction(Conn& conn, std::string_view partner_key) {
  const std::string key(partner_key);
  if (key.rfind("S:", 0) == 0) return -1;
  if (key.rfind("C:", 0) == 0 || key.rfind("T:", 0) == 0) return 1;
  const std::string dimension = partner_dimension_key(conn, key);
  if (dimension.rfind("P:", 0) == 0 && numeric_id(dimension.substr(2))) {
    Stmt partner(conn, "SELECT is_customer, is_supplier FROM partner WHERE id = ?;");
    partner.bind(1, std::stoll(dimension.substr(2)));
    if (partner.step()) {
      const bool is_customer = partner.i64(0) != 0;
      const bool is_supplier = partner.i64(1) != 0;
      // 单一角色可以直接定方向；兼买卖或角色全 0 时不按档案硬推。
      if (is_customer != is_supplier) return is_supplier ? -1 : 1;
    }
  }
  // 兼买卖 / 档案缺失 / 未知前缀：以台账实际方向为准，两边都有时默认应收。
  // 合并后同一单位可能有多个历史键，方向按全部别名一起判断。
  const std::vector<std::string> aliases = partner_key_aliases(conn, key);
  std::string marks;
  for (std::size_t i = 0; i < aliases.size(); ++i) {
    if (i != 0) marks += ", ";
    marks += "?";
  }
  Stmt ledger(conn,
              "SELECT COALESCE(SUM(CASE WHEN direction = 1 THEN 1 ELSE 0 END), 0),"
              " COALESCE(SUM(CASE WHEN direction = -1 THEN 1 ELSE 0 END), 0)"
              " FROM ar_ap_entry WHERE partner_key IN (" + marks + ")"
              " AND status <> 'VOIDED';");
  for (std::size_t i = 0; i < aliases.size(); ++i) {
    ledger.bind(static_cast<std::int64_t>(i + 1), aliases[i]);
  }
  if (ledger.step()) {
    const std::int64_t receivable = ledger.i64(0);
    const std::int64_t payable = ledger.i64(1);
    if (receivable == 0 && payable > 0) return -1;
  }
  return 1;
}

}  // namespace xiaotu
