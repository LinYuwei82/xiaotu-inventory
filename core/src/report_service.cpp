#include "xiaotu/report_service.h"

#include "xiaotu/db.h"

#include <algorithm>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "xiaotu/partner_resolve.h"
#include "xiaotu/qty.h"

namespace xiaotu {
namespace {

// 往来档案名称：优先按 partner_key 前缀查档案，查不到再回落到台账上的名称快照。
std::string archive_name(Conn& conn, const std::string& partner_key) {
  return partner_key_name(conn, partner_key);
}

std::string ledger_name(Conn& conn, const std::string& partner_key) {
  Stmt entry(conn,
             "SELECT partner_name FROM ar_ap_entry WHERE partner_key = ?"
             " ORDER BY id DESC LIMIT 1;");
  entry.bind(1, partner_key);
  if (entry.step()) return entry.text(0);
  Stmt settlement(conn,
                  "SELECT partner_name FROM settlement WHERE partner_key = ?"
                  " ORDER BY id DESC LIMIT 1;");
  settlement.bind(1, partner_key);
  if (settlement.step()) return settlement.text(0);
  return {};
}

struct StatementRaw {
  std::string date;
  std::int64_t id = 0;
  int rank = 0;  // 同一天先列单据，再列核销
  StatementLine line;
};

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

}  // namespace

namespace {

// 键里的 id 必须是纯数字，避免把畸形键拼进 stoll 或 SQL 参数。
bool numeric_id(std::string_view text) {
  if (text.empty()) return false;
  return std::all_of(text.begin(), text.end(),
                     [](char ch) { return ch >= '0' && ch <= '9'; });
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

}  // namespace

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

bool ReportService::stream_stock_ledger(
    const ReportFilter& filter,
    const std::function<bool(const LedgerDetailRow&)>& sink) const {
  // 键集分页：按 l.id 倒序逐批短读，批次之间释放读连接，慢速写出不占连接。
  std::int64_t remaining = filter.limit > 0 ? static_cast<std::int64_t>(filter.limit) : -1;
  std::int64_t offset = filter.offset;
  std::int64_t last_id = 0;
  bool has_cursor = false;
  while (remaining != 0) {
    const std::int64_t batch_limit =
        remaining < 0 ? kStreamBatchRows : std::min(remaining, kStreamBatchRows);
    std::vector<LedgerDetailRow> batch;
    db_.read([&](Conn& conn) {
      Stmt stmt(conn,
                "SELECT l.id, l.biz_time, l.biz_type, h.doc_no, h.doc_date, i.code, i.name,"
                " w.name, l.qty, l.amount_cents, COALESCE(h.biz_category, '')"
                " FROM stock_ledger l"
                " JOIN doc_header h ON h.id = l.doc_id"
                " JOIN item i ON i.id = l.item_id"
                " JOIN warehouse w ON w.id = l.warehouse_id"
                " WHERE (? = '' OR substr(l.biz_time, 1, 10) >= ?)"
                "   AND (? = '' OR substr(l.biz_time, 1, 10) <= ?)"
                "   AND (? = 0 OR l.item_id = ?)"
                "   AND (? = 0 OR l.warehouse_id = ?)"
                "   AND (? = 0 OR l.qty * ? > 0)"
                "   AND (? = '' OR COALESCE(h.biz_category, '') = ?)"
                "   AND (? = 0 OR l.id < ?)"
                " ORDER BY l.id DESC LIMIT ? OFFSET ?;");
      stmt.bind(1, filter.from)
          .bind(2, filter.from)
          .bind(3, filter.to)
          .bind(4, filter.to)
          .bind(5, filter.item_id)
          .bind(6, filter.item_id)
          .bind(7, filter.warehouse_id)
          .bind(8, filter.warehouse_id)
          .bind(9, static_cast<std::int64_t>(filter.qty_direction))
          .bind(10, static_cast<std::int64_t>(filter.qty_direction))
          .bind(11, filter.biz_category)
          .bind(12, filter.biz_category)
          .bind(13, has_cursor ? std::int64_t{1} : std::int64_t{0})
          .bind(14, last_id)
          .bind(15, batch_limit)
          .bind(16, static_cast<std::int64_t>(offset));
      while (stmt.step()) {
        batch.push_back(map_ledger_row(stmt));
      }
    });
    if (batch.empty()) {
      break;
    }
    for (const auto& row : batch) {
      if (!sink(row)) {
        return false;
      }
    }
    last_id = batch.back().id;
    has_cursor = true;
    offset = 0;  // 偏移只作用于首批
    if (remaining > 0) {
      remaining -= static_cast<std::int64_t>(batch.size());
    }
    if (static_cast<std::int64_t>(batch.size()) < batch_limit) {
      break;
    }
  }
  return true;
}

std::vector<LedgerDetailRow> ReportService::stock_ledger(const ReportFilter& filter) const {
  std::vector<LedgerDetailRow> rows;
  stream_stock_ledger(filter, [&rows](const LedgerDetailRow& row) {
    rows.push_back(row);
    return true;
  });
  return rows;
}

std::vector<GoodsFlowRow> ReportService::goods_flow(const ReportFilter& filter) const {
  const std::string from_start = filter.from.empty() ? std::string{} : filter.from + " 00:00:00";
  std::vector<GoodsFlowRow> rows;
  db_.read([&](Conn& conn) {
    Stmt stmt(conn,
              "SELECT item_id, item_code, item_name, unit, warehouse_code, warehouse_name,"
              " opening_qty, in_qty, out_qty, opening_qty + in_qty - out_qty AS closing_qty,"
              " in_amount_cents, out_amount_cents, adjust_amount_cents"
              " FROM ("
              "   SELECT i.id AS item_id, i.code AS item_code, i.name AS item_name,"
              "     i.unit, w.code AS warehouse_code, w.name AS warehouse_name,"
              "     SUM(CASE WHEN l.biz_time < ?1 THEN l.qty ELSE 0 END) AS opening_qty,"
              "     SUM(CASE WHEN l.biz_time >= ?1"
              "              AND (?2 = '' OR substr(l.biz_time, 1, 10) <= ?2)"
              "              AND l.qty > 0 THEN l.qty ELSE 0 END) AS in_qty,"
              "     SUM(CASE WHEN l.biz_time >= ?1"
              "              AND (?2 = '' OR substr(l.biz_time, 1, 10) <= ?2)"
              "              AND l.qty < 0 THEN -l.qty ELSE 0 END) AS out_qty,"
              "     SUM(CASE WHEN l.biz_time >= ?1"
              "              AND (?2 = '' OR substr(l.biz_time, 1, 10) <= ?2)"
              "              AND l.qty > 0 THEN l.amount_cents ELSE 0 END) AS in_amount_cents,"
              "     SUM(CASE WHEN l.biz_time >= ?1"
              "              AND (?2 = '' OR substr(l.biz_time, 1, 10) <= ?2)"
              "              AND l.qty < 0 THEN -l.amount_cents ELSE 0 END) AS out_amount_cents,"
              // 数量为 0、只动金额的流水单列「其他调整」，不并入收入/发出两侧。
              "     SUM(CASE WHEN l.biz_time >= ?1"
              "              AND (?2 = '' OR substr(l.biz_time, 1, 10) <= ?2)"
              "              AND l.qty = 0 THEN l.amount_cents ELSE 0 END) AS adjust_amount_cents"
              "   FROM stock_ledger l"
              "   JOIN item i ON i.id = l.item_id"
              "   JOIN warehouse w ON w.id = l.warehouse_id"
              "   WHERE (?3 = 0 OR l.warehouse_id = ?3)"
              "     AND (?4 = 0 OR l.item_id = ?4)"
              "   GROUP BY i.id, w.id"
              " ) t"
              " WHERE opening_qty <> 0 OR in_qty <> 0 OR out_qty <> 0"
              "    OR in_amount_cents <> 0 OR out_amount_cents <> 0 OR adjust_amount_cents <> 0"
              " ORDER BY item_code, warehouse_code;");
    // 我们的 Stmt 只支持位置绑定，这里重复绑定同一参数值。
    stmt.bind(1, from_start)
        .bind(2, filter.to)
        .bind(3, filter.warehouse_id)
        .bind(4, filter.item_id);
    while (stmt.step()) {
      GoodsFlowRow row;
      row.item_id = stmt.i64(0);
      row.item_code = stmt.text(1);
      row.item_name = stmt.text(2);
      row.unit = stmt.text(3);
      row.warehouse_code = stmt.text(4);
      row.warehouse_name = stmt.text(5);
      row.opening_qty = stmt.i64(6);
      row.in_qty = stmt.i64(7);
      row.out_qty = stmt.i64(8);
      row.closing_qty = stmt.i64(9);
      row.in_amount_cents = stmt.i64(10);
      row.out_amount_cents = stmt.i64(11);
      row.adjust_amount_cents = stmt.i64(12);
      rows.push_back(std::move(row));
    }
  });
  return rows;
}

std::vector<InventorySummaryRow> ReportService::inventory_summary(
    const ReportFilter& filter) const {
  const std::string from_start = filter.from.empty() ? std::string{} : filter.from + " 00:00:00";
  std::vector<InventorySummaryRow> rows;
  db_.read([&](Conn& conn) {
    Stmt stmt(conn,
              "SELECT item_id, item_code, item_name, unit,"
              " opening_qty, in_qty, out_qty, opening_qty + in_qty - out_qty AS closing_qty,"
              " opening_amount, in_amount, out_amount, adjust_amount,"
              " opening_amount + in_amount - out_amount + adjust_amount AS closing_amount"
              " FROM ("
              "   SELECT i.id AS item_id, i.code AS item_code, i.name AS item_name, i.unit,"
              "     SUM(CASE WHEN l.biz_time < ?1 THEN l.qty ELSE 0 END) AS opening_qty,"
              "     SUM(CASE WHEN l.biz_time < ?1 THEN l.amount_cents ELSE 0 END) AS opening_amount,"
              "     SUM(CASE WHEN l.biz_time >= ?1"
              "              AND (?2 = '' OR substr(l.biz_time, 1, 10) <= ?2)"
              "              AND l.qty > 0 THEN l.qty ELSE 0 END) AS in_qty,"
              "     SUM(CASE WHEN l.biz_time >= ?1"
              "              AND (?2 = '' OR substr(l.biz_time, 1, 10) <= ?2)"
              "              AND l.qty > 0 THEN l.amount_cents ELSE 0 END) AS in_amount,"
              "     SUM(CASE WHEN l.biz_time >= ?1"
              "              AND (?2 = '' OR substr(l.biz_time, 1, 10) <= ?2)"
              "              AND l.qty < 0 THEN -l.qty ELSE 0 END) AS out_qty,"
              "     SUM(CASE WHEN l.biz_time >= ?1"
              "              AND (?2 = '' OR substr(l.biz_time, 1, 10) <= ?2)"
              "              AND l.qty < 0 THEN -l.amount_cents ELSE 0 END) AS out_amount,"
              // 数量为 0、只动金额的流水单列「其他调整」，期末金额要把这一侧加回来。
              "     SUM(CASE WHEN l.biz_time >= ?1"
              "              AND (?2 = '' OR substr(l.biz_time, 1, 10) <= ?2)"
              "              AND l.qty = 0 THEN l.amount_cents ELSE 0 END) AS adjust_amount"
              "   FROM stock_ledger l"
              "   JOIN item i ON i.id = l.item_id"
              "   WHERE (?3 = 0 OR l.warehouse_id = ?3)"
              "     AND (?4 = 0 OR l.item_id = ?4)"
              "   GROUP BY i.id"
              " ) t"
              " WHERE opening_qty <> 0 OR in_qty <> 0 OR out_qty <> 0"
              "    OR opening_amount <> 0 OR in_amount <> 0 OR out_amount <> 0"
              "    OR adjust_amount <> 0"
              " ORDER BY item_code;");
    stmt.bind(1, from_start)
        .bind(2, filter.to)
        .bind(3, filter.warehouse_id)
        .bind(4, filter.item_id);
    while (stmt.step()) {
      InventorySummaryRow row;
      row.item_id = stmt.i64(0);
      row.item_code = stmt.text(1);
      row.item_name = stmt.text(2);
      row.unit = stmt.text(3);
      row.opening_qty = stmt.i64(4);
      row.in_qty = stmt.i64(5);
      row.out_qty = stmt.i64(6);
      row.closing_qty = stmt.i64(7);
      row.opening_amount_cents = stmt.i64(8);
      row.in_amount_cents = stmt.i64(9);
      row.out_amount_cents = stmt.i64(10);
      row.adjust_amount_cents = stmt.i64(11);
      row.closing_amount_cents = stmt.i64(12);
      rows.push_back(std::move(row));
    }
  });
  return rows;
}

std::vector<SalesProfitRow> ReportService::sales_profit(const ReportFilter& filter) const {
  std::vector<SalesProfitRow> rows;
  db_.read([&](Conn& conn) {
    Stmt stmt(conn,
              " SELECT i.id, i.code, i.name, i.unit,"
              " SUM(CASE WHEN h.doc_type = 'SAL_RET' THEN -l.qty ELSE l.qty END) AS qty,"
              " SUM(CASE WHEN h.doc_type = 'SAL_RET' THEN -l.amount_cents"
              "          ELSE l.amount_cents END) AS revenue_cents,"
              " -SUM(COALESCE(s.amount_cents, 0)) AS cost_cents"
              " FROM doc_header h"
              " JOIN doc_line l ON l.doc_id = h.id"
              " JOIN item i ON i.id = l.item_id"
              " LEFT JOIN stock_ledger s ON s.doc_id = h.id AND s.doc_line_id = l.id"
              "   AND s.biz_type = h.doc_type"
              " WHERE h.doc_type IN ('SAL_OUT', 'SAL_RET') AND h.status = 'APPROVED'"
              "   AND (? = '' OR h.doc_date >= ?)"
              "   AND (? = '' OR h.doc_date <= ?)"
              "   AND (? = 0 OR l.item_id = ?)"
              "   AND (? = 0 OR h.customer_id = ?)"
              " GROUP BY i.id"
              " ORDER BY i.code;");
    stmt.bind(1, filter.from)
        .bind(2, filter.from)
        .bind(3, filter.to)
        .bind(4, filter.to)
        .bind(5, filter.item_id)
        .bind(6, filter.item_id)
        .bind(7, filter.customer_id)
        .bind(8, filter.customer_id);
    while (stmt.step()) {
      SalesProfitRow row;
      row.item_id = stmt.i64(0);
      row.item_code = stmt.text(1);
      row.item_name = stmt.text(2);
      row.unit = stmt.text(3);
      row.qty = stmt.i64(4);
      row.revenue_cents = stmt.i64(5);
      row.cost_cents = stmt.i64(6);
      row.profit_cents = row.revenue_cents - row.cost_cents;
      rows.push_back(std::move(row));
    }
  });
  return rows;
}

std::vector<PurchaseDetailRow> ReportService::purchase_detail(const ReportFilter& filter) const {
  std::vector<PurchaseDetailRow> rows;
  db_.read([&](Conn& conn) {
    rows = load_purchase_rows(conn, filter, filter.limit);
  });
  return rows;
}

bool ReportService::stream_purchase_detail(
    const ReportFilter& filter,
    const std::function<bool(const PurchaseDetailRow&)>& sink) const {
  // 键集分页：(doc_date, doc_no, l.id) 递增，逐批短读后释放读连接再写出。
  std::int64_t remaining = filter.limit > 0 ? static_cast<std::int64_t>(filter.limit) : -1;
  std::int64_t offset = filter.offset;
  std::string cursor_date;
  std::string cursor_doc_no;
  std::int64_t cursor_line_id = 0;
  bool has_cursor = false;
  while (remaining != 0) {
    const std::int64_t batch_limit =
        remaining < 0 ? kStreamBatchRows : std::min(remaining, kStreamBatchRows);
    std::vector<PurchaseDetailRow> batch;
    db_.read([&](Conn& conn) {
      Stmt stmt(conn,
                "SELECT h.doc_date, h.doc_no, h.doc_type,"
                " COALESCE(NULLIF(s.name, ''), NULLIF(h.customer, ''), '未指定供应商'),"
                " h.partner_id,"
                " l.item_id, i.code, i.name, i.spec, i.unit, w.name,"
                " l.qty, l.price_cents, l.amount_cents, l.id"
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
                "   AND (? = 0 OR h.doc_date > ?"
                "        OR (h.doc_date = ? AND (h.doc_no > ?"
                "            OR (h.doc_no = ? AND l.id > ?))))"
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
          .bind(11, has_cursor ? std::int64_t{1} : std::int64_t{0})
          .bind(12, cursor_date)
          .bind(13, cursor_date)
          .bind(14, cursor_doc_no)
          .bind(15, cursor_doc_no)
          .bind(16, cursor_line_id)
          .bind(17, batch_limit)
          .bind(18, static_cast<std::int64_t>(offset));
      while (stmt.step()) {
        batch.push_back(map_purchase_row(stmt));
        cursor_line_id = stmt.i64(14);
      }
    });
    if (batch.empty()) {
      break;
    }
    for (const auto& row : batch) {
      if (!sink(row)) {
        return false;
      }
    }
    cursor_date = batch.back().date;
    cursor_doc_no = batch.back().doc_no;
    // cursor_line_id 已在读取批次时同步到最后一行。
    has_cursor = true;
    offset = 0;  // 偏移只作用于首批
    if (remaining > 0) {
      remaining -= static_cast<std::int64_t>(batch.size());
    }
    if (static_cast<std::int64_t>(batch.size()) < batch_limit) {
      break;
    }
  }
  return true;
}

std::vector<PurchaseSupplierSummaryRow> ReportService::purchase_summary_by_supplier(
    const ReportFilter& filter) const {
  // 汇总需要全部明细，不受分页 limit 影响；键 = 供应商名称 + ID，天然按名称升序。
  std::map<std::string, PurchaseSupplierSummaryRow> grouped;
  db_.read([&](Conn& conn) {
    for (const auto& row : load_purchase_rows(conn, filter, 0)) {
      const std::string key = row.supplier + '\x1f' + std::to_string(row.partner_id);
      auto& summary = grouped[key];
      summary.partner_id = row.partner_id;
      summary.supplier = row.supplier;
      summary.qty += row.qty;
      summary.amount_cents += row.amount_cents;
      if (row.kind == "采购入库") {
        summary.in_qty += row.qty;
        summary.in_amount_cents += row.amount_cents;
      } else {
        summary.return_amount_cents += -row.amount_cents;
      }
    }
  });
  std::vector<PurchaseSupplierSummaryRow> rows;
  rows.reserve(grouped.size());
  for (auto& [key, summary] : grouped) {
    summary.has_inbound = summary.in_qty > 0;
    // 入库均价只用入库行，退货不参与；无入库时保持 0 并由 has_inbound 提示显示「—」。
    summary.avg_price_cents =
        summary.has_inbound ? avg_price_cents(summary.in_qty, summary.in_amount_cents) : 0;
    rows.push_back(std::move(summary));
  }
  return rows;
}

std::vector<PurchaseItemSummaryRow> ReportService::purchase_summary_by_item(
    const ReportFilter& filter) const {
  // 键 = 商品编码 + ID，按商品编码升序输出。
  std::map<std::string, PurchaseItemSummaryRow> grouped;
  db_.read([&](Conn& conn) {
    for (const auto& row : load_purchase_rows(conn, filter, 0)) {
      const std::string key = row.item_code + '\x1f' + std::to_string(row.item_id);
      auto& summary = grouped[key];
      summary.item_id = row.item_id;
      summary.item_code = row.item_code;
      summary.item_name = row.item_name;
      summary.spec = row.spec;
      summary.unit = row.unit;
      summary.qty += row.qty;
      summary.amount_cents += row.amount_cents;
      if (row.kind == "采购入库") {
        summary.in_qty += row.qty;
        summary.in_amount_cents += row.amount_cents;
      } else {
        summary.return_amount_cents += -row.amount_cents;
      }
    }
  });
  std::vector<PurchaseItemSummaryRow> rows;
  rows.reserve(grouped.size());
  for (auto& [key, summary] : grouped) {
    summary.has_inbound = summary.in_qty > 0;
    summary.avg_price_cents =
        summary.has_inbound ? avg_price_cents(summary.in_qty, summary.in_amount_cents) : 0;
    rows.push_back(std::move(summary));
  }
  return rows;
}

PurchaseSummaryTotals ReportService::purchase_summary_totals(const ReportFilter& filter) const {
  PurchaseSummaryTotals totals;
  db_.read([&](Conn& conn) {
    for (const auto& row : load_purchase_rows(conn, filter, 0)) {
      totals.qty += row.qty;
      totals.amount_cents += row.amount_cents;
      if (row.kind == "采购入库") {
        totals.in_qty += row.qty;
        totals.in_amount_cents += row.amount_cents;
      } else {
        totals.return_amount_cents += -row.amount_cents;
      }
    }
  });
  totals.has_inbound = totals.in_qty > 0;
  totals.avg_price_cents =
      totals.has_inbound ? avg_price_cents(totals.in_qty, totals.in_amount_cents) : 0;
  return totals;
}

std::vector<OtherFlowSummaryRow> ReportService::other_flow_summary(
    const ReportFilter& filter) const {
  // 只统计已审核的其他出入库单据：被反审核的单据连同其回冲行一起排除。
  std::map<std::string, OtherFlowSummaryRow> grouped;
  db_.read([&](Conn& conn) {
    Stmt stmt(conn,
              "SELECT h.biz_category,"
              " SUM(CASE WHEN l.qty > 0 THEN l.qty ELSE 0 END),"
              " SUM(CASE WHEN l.qty > 0 THEN l.amount_cents ELSE 0 END),"
              " SUM(CASE WHEN l.qty < 0 THEN -l.qty ELSE 0 END),"
              " SUM(CASE WHEN l.qty < 0 THEN -l.amount_cents ELSE 0 END)"
              " FROM stock_ledger l"
              " JOIN doc_header h ON h.id = l.doc_id"
              " WHERE h.doc_type IN ('OTH_IN', 'OTH_OUT') AND h.status = 'APPROVED'"
              "   AND (? = '' OR substr(l.biz_time, 1, 10) >= ?)"
              "   AND (? = '' OR substr(l.biz_time, 1, 10) <= ?)"
              "   AND (? = 0 OR l.warehouse_id = ?)"
              "   AND (? = '' OR COALESCE(h.biz_category, '') = ?)"
              " GROUP BY h.biz_category;");
    stmt.bind(1, filter.from)
        .bind(2, filter.from)
        .bind(3, filter.to)
        .bind(4, filter.to)
        .bind(5, filter.warehouse_id)
        .bind(6, filter.warehouse_id)
        .bind(7, filter.biz_category)
        .bind(8, filter.biz_category);
    while (stmt.step()) {
      OtherFlowSummaryRow row;
      row.category = stmt.text(0);
      row.in_qty = stmt.i64(1);
      row.in_amount_cents = stmt.i64(2);
      row.out_qty = stmt.i64(3);
      row.out_amount_cents = stmt.i64(4);
      grouped[row.category] = std::move(row);
    }
  });
  // 固定顺序：赠品、期初、领用、报损、其他，保证页面与导出稳定。
  auto rank = [](const std::string& category) {
    if (category == "GIFT") return 0;
    if (category == "OPENING") return 1;
    if (category == "USAGE") return 2;
    if (category == "LOSS") return 3;
    if (category == "OTHER") return 4;
    return 5;
  };
  std::vector<OtherFlowSummaryRow> rows;
  rows.reserve(grouped.size());
  for (auto& [category, row] : grouped) {
    rows.push_back(std::move(row));
  }
  std::sort(rows.begin(), rows.end(), [&](const OtherFlowSummaryRow& left,
                                          const OtherFlowSummaryRow& right) {
    const int left_rank = rank(left.category);
    const int right_rank = rank(right.category);
    return left_rank != right_rank ? left_rank < right_rank : left.category < right.category;
  });
  return rows;
}

ReportTotals ReportService::purchase_detail_totals(const ReportFilter& filter) const {
  // 直接在库里聚合，避免导出时把全表明细读进内存；口径与 load_purchase_rows 一致
  // （退货数量与金额取负、同样的关联与筛选）。合计按全量算，不受分页 offset 影响。
  ReportTotals totals;
  db_.read([&](Conn& conn) {
    Stmt stmt(conn,
              "SELECT COUNT(*),"
              " COALESCE(SUM(CASE WHEN h.doc_type = 'PUR_RET' THEN -l.qty ELSE l.qty END), 0),"
              " COALESCE(SUM(CASE WHEN h.doc_type = 'PUR_RET' THEN -l.amount_cents"
              "                   ELSE l.amount_cents END), 0)"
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
              "   AND (? = 0 OR h.warehouse_id = ?);");
    stmt.bind(1, filter.from)
        .bind(2, filter.from)
        .bind(3, filter.to)
        .bind(4, filter.to)
        .bind(5, filter.supplier_id)
        .bind(6, filter.supplier_id)
        .bind(7, filter.item_id)
        .bind(8, filter.item_id)
        .bind(9, filter.warehouse_id)
        .bind(10, filter.warehouse_id);
    if (stmt.step()) {
      totals.rows = stmt.i64(0);
      totals.qty = stmt.i64(1);
      totals.amount_cents = stmt.i64(2);
    }
  });
  return totals;
}

ReportTotals ReportService::stock_ledger_totals(const ReportFilter& filter) const {
  ReportTotals totals;
  db_.read([&](Conn& conn) {
    Stmt stmt(conn,
              "SELECT COUNT(*), COALESCE(SUM(l.qty), 0), COALESCE(SUM(l.amount_cents), 0)"
              " FROM stock_ledger l"
              " JOIN doc_header h ON h.id = l.doc_id"
              " WHERE (? = '' OR substr(l.biz_time, 1, 10) >= ?)"
              "   AND (? = '' OR substr(l.biz_time, 1, 10) <= ?)"
              "   AND (? = 0 OR l.item_id = ?)"
              "   AND (? = 0 OR l.warehouse_id = ?)"
              "   AND (? = 0 OR l.qty * ? > 0)"
              "   AND (? = '' OR COALESCE(h.biz_category, '') = ?);");
    stmt.bind(1, filter.from)
        .bind(2, filter.from)
        .bind(3, filter.to)
        .bind(4, filter.to)
        .bind(5, filter.item_id)
        .bind(6, filter.item_id)
        .bind(7, filter.warehouse_id)
        .bind(8, filter.warehouse_id)
        .bind(9, static_cast<std::int64_t>(filter.qty_direction))
        .bind(10, static_cast<std::int64_t>(filter.qty_direction))
        .bind(11, filter.biz_category)
        .bind(12, filter.biz_category);
    if (stmt.step()) {
      totals.rows = stmt.i64(0);
      totals.qty = stmt.i64(1);
      totals.amount_cents = stmt.i64(2);
    }
  });
  return totals;
}

std::vector<AgingRow> ReportService::ar_ap_aging(int direction, std::string_view as_of) const {
  std::vector<AgingRow> rows;
  db_.read([&](Conn& conn) {
    Stmt stmt(conn,
              // 归集前把历史 C:/S: 键折成 partner 维度，与新 P: 键合并成一行；
              // 合并过的档案沿 merged_into 链折算到保留档案；T: 与查不到归属的键保持自身。
              "WITH RECURSIVE merge_chain(src_id, root_id) AS ("
              "  SELECT id, id FROM partner WHERE merged_into = 0"
              "  UNION ALL SELECT p.id, m.root_id FROM partner p"
              "    JOIN merge_chain m ON p.merged_into = m.src_id),"
              " key_dim(key, dim) AS ("
              "  SELECT 'P:' || src_id, 'P:' || root_id FROM merge_chain"
              "  UNION ALL SELECT 'C:' || c.id, 'P:' || COALESCE(mc.root_id, c.id)"
              "    FROM customer c LEFT JOIN merge_chain mc ON mc.src_id = c.id"
              "  UNION ALL SELECT 'S:' || m.legacy_id, 'P:' || COALESCE(mc.root_id, m.partner_id)"
              "    FROM partner_legacy_map m LEFT JOIN merge_chain mc ON mc.src_id = m.partner_id)"
              " SELECT COALESCE(d.dim, t.partner_key) AS dim_key,"
              " COALESCE(NULLIF(p.name, ''), MAX(t.partner_name)) AS partner_name,"
              " t.direction,"
              " SUM(t.outstanding_cents) AS total_cents,"
              " SUM(CASE WHEN t.due_date = '' OR t.due_date >= ?1 THEN t.outstanding_cents ELSE 0 END)"
              "   AS not_due_cents,"
              " SUM(CASE WHEN t.due_date <> '' AND t.due_date < ?1"
              "          AND CAST(julianday(?1) - julianday(t.due_date) AS INTEGER) BETWEEN 1 AND 30"
              "          THEN t.outstanding_cents ELSE 0 END) AS d1_30_cents,"
              " SUM(CASE WHEN t.due_date <> '' AND t.due_date < ?1"
              "          AND CAST(julianday(?1) - julianday(t.due_date) AS INTEGER) BETWEEN 31 AND 60"
              "          THEN t.outstanding_cents ELSE 0 END) AS d31_60_cents,"
              " SUM(CASE WHEN t.due_date <> '' AND t.due_date < ?1"
              "          AND CAST(julianday(?1) - julianday(t.due_date) AS INTEGER) BETWEEN 61 AND 90"
              "          THEN t.outstanding_cents ELSE 0 END) AS d61_90_cents,"
              " SUM(CASE WHEN t.due_date <> '' AND t.due_date < ?1"
              "          AND CAST(julianday(?1) - julianday(t.due_date) AS INTEGER) > 90"
              "          THEN t.outstanding_cents ELSE 0 END) AS d90_plus_cents"
              " FROM (SELECT e.partner_key, e.partner_name, e.direction, e.due_date,"
              "         e.amount_cents - COALESCE(("
              "           SELECT SUM(a.amount_cents) FROM settlement_allocation a"
              "           JOIN settlement s ON s.id = a.settlement_id"
              "           WHERE a.entry_id = e.id AND s.settled_on <= ?1), 0)"
              "           AS outstanding_cents"
              "       FROM ar_ap_entry e"
              // 时点快照：业务日期晚于截止日的不计入。
              "       WHERE e.status <> 'VOIDED' AND e.biz_date <= ?1"
              "         AND (?2 = 0 OR e.direction = ?2)) t"
              " LEFT JOIN key_dim d ON d.key = t.partner_key"
              " LEFT JOIN partner p ON p.id = CASE"
              "   WHEN COALESCE(d.dim, t.partner_key) LIKE 'P:%'"
              "   THEN CAST(substr(COALESCE(d.dim, t.partner_key), 3) AS INTEGER) ELSE 0 END"
              " WHERE t.outstanding_cents <> 0"
              " GROUP BY COALESCE(d.dim, t.partner_key), t.direction"
              " ORDER BY total_cents DESC;");
    stmt.bind(1, std::string(as_of)).bind(2, static_cast<std::int64_t>(direction));
    while (stmt.step()) {
      AgingRow row;
      row.partner_key = stmt.text(0);
      row.partner_name = stmt.text(1);
      row.direction = static_cast<int>(stmt.i64(2));
      row.total_cents = stmt.i64(3);
      row.not_due_cents = stmt.i64(4);
      row.d1_30_cents = stmt.i64(5);
      row.d31_60_cents = stmt.i64(6);
      row.d61_90_cents = stmt.i64(7);
      row.d90_plus_cents = stmt.i64(8);
      rows.push_back(std::move(row));
    }
  });
  return rows;
}

StatementResult ReportService::partner_statement(std::string_view partner_key, int direction,
                                                 std::string_view from,
                                                 std::string_view to) const {
  StatementResult result;
  result.partner_key = std::string(partner_key);
  result.direction = direction == -1 ? -1 : 1;
  result.from = std::string(from);
  result.to = std::string(to);

  const std::string from_text = result.from;
  const std::string to_text = result.to;
  db_.read([&](Conn& conn) {
    result.partner_name = archive_name(conn, result.partner_key);
    if (result.partner_name.empty()) {
      result.partner_name = ledger_name(conn, result.partner_key);
    }
    // 同一单位的历史 C:/S: 单与新 P: 单合并对账：按 partner 维度取全部别名键。
    const std::vector<std::string> aliases = partner_key_aliases(conn, result.partner_key);
    const std::string marks = mark_list(aliases.size());

    // 期初：期间开始前的单据金额减去已核销金额（含撤销产生的负数记录）。
    Stmt opening(conn,
                 "SELECT COALESCE((SELECT SUM(amount_cents) FROM ar_ap_entry"
                 "                 WHERE partner_key IN (" + marks + ") AND direction = ?"
                 "                   AND status <> 'VOIDED' AND biz_date < ?), 0)"
                 "     - COALESCE((SELECT SUM(amount_cents) FROM settlement"
                 "                 WHERE partner_key IN (" + marks + ") AND direction = ?"
                 "                   AND settled_on < ?), 0);");
    int index = 1;
    for (const auto& alias : aliases) opening.bind(index++, alias);
    opening.bind(index++, static_cast<std::int64_t>(result.direction));
    opening.bind(index++, from_text);
    for (const auto& alias : aliases) opening.bind(index++, alias);
    opening.bind(index++, static_cast<std::int64_t>(result.direction));
    opening.bind(index++, from_text);
    if (opening.step()) result.opening_cents = opening.i64(0);

    std::vector<StatementRaw> raw;
    {
      Stmt stmt(conn,
                "SELECT id, biz_date, doc_no, doc_type, amount_cents FROM ar_ap_entry"
                " WHERE partner_key IN (" + marks + ") AND direction = ?"
                "   AND status <> 'VOIDED'"
                "   AND (? = '' OR biz_date >= ?)"
                "   AND (? = '' OR biz_date <= ?)"
                " ORDER BY biz_date, id;");
      int line_index = 1;
      for (const auto& alias : aliases) stmt.bind(line_index++, alias);
      stmt.bind(line_index++, static_cast<std::int64_t>(result.direction))
          .bind(line_index++, from_text)
          .bind(line_index++, from_text)
          .bind(line_index++, to_text)
          .bind(line_index++, to_text);
      while (stmt.step()) {
        StatementRaw row;
        row.id = stmt.i64(0);
        row.date = stmt.text(1);
        row.rank = 0;
        row.line.date = row.date;
        row.line.kind = "DOC";
        row.line.doc_no = stmt.text(2);
        row.line.doc_type = stmt.text(3);
        const std::int64_t delta = stmt.i64(4);
        if (delta >= 0) row.line.increase_cents = delta;
        else row.line.decrease_cents = -delta;
        raw.push_back(std::move(row));
      }
    }
    {
      Stmt stmt(conn,
                "SELECT s.id, s.settled_on, s.settle_no, s.amount_cents, s.reverses_id, s.note,"
                "       COALESCE(o.settle_no, '')"
                " FROM settlement s"
                " LEFT JOIN settlement o ON o.id = s.reverses_id"
                " WHERE s.partner_key IN (" + marks + ") AND s.direction = ?"
                "   AND (? = '' OR s.settled_on >= ?)"
                "   AND (? = '' OR s.settled_on <= ?)"
                " ORDER BY s.settled_on, s.id;");
      int settle_index = 1;
      for (const auto& alias : aliases) stmt.bind(settle_index++, alias);
      stmt.bind(settle_index++, static_cast<std::int64_t>(result.direction))
          .bind(settle_index++, from_text)
          .bind(settle_index++, from_text)
          .bind(settle_index++, to_text)
          .bind(settle_index++, to_text);
      while (stmt.step()) {
        StatementRaw row;
        row.id = stmt.i64(0);
        row.date = stmt.text(1);
        row.rank = 1;
        row.line.date = row.date;
        row.line.kind = "SETTLE";
        row.line.doc_no = stmt.text(2);
        row.line.note = stmt.text(5);
        row.line.is_reverse = stmt.i64(4) != 0;
        row.line.reverses_no = stmt.text(6);
        const std::int64_t delta = -stmt.i64(3);
        if (delta >= 0) row.line.increase_cents = delta;
        else row.line.decrease_cents = -delta;
        raw.push_back(std::move(row));
      }
    }

    std::stable_sort(raw.begin(), raw.end(), [](const StatementRaw& a, const StatementRaw& b) {
      if (a.date != b.date) return a.date < b.date;
      if (a.rank != b.rank) return a.rank < b.rank;
      return a.id < b.id;
    });

    std::int64_t balance = result.opening_cents;
    for (auto& row : raw) {
      balance += row.line.increase_cents - row.line.decrease_cents;
      row.line.balance_cents = balance;
      result.increase_cents += row.line.increase_cents;
      result.decrease_cents += row.line.decrease_cents;
      if (row.line.kind == "SETTLE") {
        // 净额按「减少 − 增加」口径：正常收付款为正，撤销冲回为负。
        result.settle_net_cents += row.line.decrease_cents - row.line.increase_cents;
        if (row.line.is_reverse) {
          ++result.reverse_count;
          result.reverse_cents += row.line.increase_cents;
        }
      }
      result.lines.push_back(std::move(row.line));
    }
    result.closing_cents = balance;
  });
  return result;
}

std::vector<SalesSummaryRow> ReportService::sales_summary(const ReportFilter& filter,
                                                          std::string_view dimension) const {
  const bool by_salesperson = dimension == "salesperson";
  const std::string group_column = by_salesperson ? "h.salesperson_id" : "h.customer_id";
  const std::string name_expression =
      by_salesperson ? "COALESCE(NULLIF(MAX(h.salesperson_name), ''), '未指定业务员')"
                     : "COALESCE(NULLIF(MAX(h.customer), ''), '未指定客户')";  std::vector<SalesSummaryRow> rows;
  db_.read([&](Conn& conn) {
    Stmt stmt(conn,
              "SELECT " + group_column + ", " + name_expression +
                  ", COUNT(DISTINCT h.id), COUNT(DISTINCT h.customer_id),"
                  " SUM(CASE WHEN h.doc_type = 'SAL_OUT' THEN l.qty ELSE -l.qty END),"
                  " SUM(CASE WHEN h.doc_type = 'SAL_OUT' THEN l.amount_cents ELSE 0 END)"
                  "   AS sales_cents,"
                  " SUM(CASE WHEN h.doc_type = 'SAL_RET' THEN l.amount_cents ELSE 0 END)"
                  "   AS return_cents,"
                  " -SUM(COALESCE(s.amount_cents, 0))"
                  " FROM doc_header h"
                  " JOIN doc_line l ON l.doc_id = h.id"
                  " JOIN item i ON i.id = l.item_id"
                  " LEFT JOIN stock_ledger s ON s.doc_id = h.id AND s.doc_line_id = l.id"
                  "   AND s.biz_type = h.doc_type"
                  " WHERE h.doc_type IN ('SAL_OUT', 'SAL_RET') AND h.status = 'APPROVED'"
                  "   AND (? = '' OR h.doc_date >= ?)"
                  "   AND (? = '' OR h.doc_date <= ?)"
                  "   AND (? = 0 OR h.customer_id = ?)"
                  "   AND (? = 0 OR l.item_id = ?)"
                  "   AND (? = 0 OR h.warehouse_id = ?)"
                  "   AND (? = 0 OR h.salesperson_id = ?)"
                  " GROUP BY " + group_column +
                  " ORDER BY (sales_cents - return_cents) DESC, " + name_expression + " ASC;");
    // 未指定分组不隐藏，按净销售额排序后自然落位。
    stmt.bind(1, filter.from)
        .bind(2, filter.from)
        .bind(3, filter.to)
        .bind(4, filter.to)
        .bind(5, filter.customer_id)
        .bind(6, filter.customer_id)
        .bind(7, filter.item_id)
        .bind(8, filter.item_id)
        .bind(9, filter.warehouse_id)
        .bind(10, filter.warehouse_id)
        .bind(11, filter.salesperson_id)
        .bind(12, filter.salesperson_id);
    while (stmt.step()) {
      SalesSummaryRow row;
      row.group_id = stmt.i64(0);
      row.name = stmt.text(1);
      row.orders = stmt.i64(2);
      row.customers = stmt.i64(3);
      row.qty = stmt.i64(4);
      row.sales_cents = stmt.i64(5);
      row.return_cents = stmt.i64(6);
      row.net_cents = row.sales_cents - row.return_cents;
      row.cost_cents = stmt.i64(7);
      row.profit_cents = row.net_cents - row.cost_cents;
      rows.push_back(std::move(row));
    }
  });
  return rows;
}

bool ReportService::stream_sales_detail(
    const ReportFilter& filter,
    const std::function<bool(const SalesDetailRow&)>& sink) const {
  // 键集分页：(doc_date, doc_no, l.id) 递增，逐批短读后释放读连接再写出。
  std::int64_t remaining = filter.limit > 0 ? static_cast<std::int64_t>(filter.limit) : -1;
  std::int64_t offset = filter.offset;
  std::string cursor_date;
  std::string cursor_doc_no;
  std::int64_t cursor_line_id = 0;
  bool has_cursor = false;
  while (remaining != 0) {
    const std::int64_t batch_limit =
        remaining < 0 ? kStreamBatchRows : std::min(remaining, kStreamBatchRows);
    std::vector<SalesDetailRow> batch;
    db_.read([&](Conn& conn) {
      Stmt stmt(conn,
                "SELECT h.doc_date, h.doc_no,"
                " COALESCE(NULLIF(h.customer, ''), '未指定客户'),"
                " COALESCE(NULLIF(h.salesperson_name, ''), '未指定业务员'),"
                " i.code, i.name, i.spec, i.unit,"
                " CASE WHEN h.doc_type = 'SAL_RET' THEN -l.qty ELSE l.qty END,"
                " l.price_cents,"
                " CASE WHEN h.doc_type = 'SAL_RET' THEN -l.amount_cents ELSE l.amount_cents END,"
                " -COALESCE(s.amount_cents, 0), l.id"
                " FROM doc_header h"
                " JOIN doc_line l ON l.doc_id = h.id"
                " JOIN item i ON i.id = l.item_id"
                " LEFT JOIN stock_ledger s ON s.doc_id = h.id AND s.doc_line_id = l.id"
                "   AND s.biz_type = h.doc_type"
                " WHERE h.doc_type IN ('SAL_OUT', 'SAL_RET') AND h.status = 'APPROVED'"
                "   AND (? = '' OR h.doc_date >= ?)"
                "   AND (? = '' OR h.doc_date <= ?)"
                "   AND (? = 0 OR h.customer_id = ?)"
                "   AND (? = 0 OR l.item_id = ?)"
                "   AND (? = 0 OR h.warehouse_id = ?)"
                "   AND (? = 0 OR h.salesperson_id = ?)"
                "   AND (? = 0 OR h.doc_date > ?"
                "        OR (h.doc_date = ? AND (h.doc_no > ?"
                "            OR (h.doc_no = ? AND l.id > ?))))"
                " ORDER BY h.doc_date, h.doc_no, l.id"
                " LIMIT ? OFFSET ?;");
      stmt.bind(1, filter.from)
          .bind(2, filter.from)
          .bind(3, filter.to)
          .bind(4, filter.to)
          .bind(5, filter.customer_id)
          .bind(6, filter.customer_id)
          .bind(7, filter.item_id)
          .bind(8, filter.item_id)
          .bind(9, filter.warehouse_id)
          .bind(10, filter.warehouse_id)
          .bind(11, filter.salesperson_id)
          .bind(12, filter.salesperson_id)
          .bind(13, has_cursor ? std::int64_t{1} : std::int64_t{0})
          .bind(14, cursor_date)
          .bind(15, cursor_date)
          .bind(16, cursor_doc_no)
          .bind(17, cursor_doc_no)
          .bind(18, cursor_line_id)
          .bind(19, batch_limit)
          .bind(20, static_cast<std::int64_t>(offset));
      while (stmt.step()) {
        batch.push_back(map_sales_row(stmt));
        cursor_line_id = stmt.i64(12);
      }
    });
    if (batch.empty()) {
      break;
    }
    for (const auto& row : batch) {
      if (!sink(row)) {
        return false;
      }
    }
    cursor_date = batch.back().date;
    cursor_doc_no = batch.back().doc_no;
    // cursor_line_id 已在读取批次时同步到最后一行。
    has_cursor = true;
    offset = 0;  // 偏移只作用于首批
    if (remaining > 0) {
      remaining -= static_cast<std::int64_t>(batch.size());
    }
    if (static_cast<std::int64_t>(batch.size()) < batch_limit) {
      break;
    }
  }
  return true;
}

std::vector<SalesDetailRow> ReportService::sales_detail(const ReportFilter& filter,
                                                        std::string_view dimension) const {
  (void)dimension;  // 两个维度的明细列相同，只是默认排序与汇总分组不同
  std::vector<SalesDetailRow> rows;
  stream_sales_detail(filter, [&rows](const SalesDetailRow& row) {
    rows.push_back(row);
    return true;
  });
  return rows;
}

SalesDetailTotals ReportService::sales_detail_totals(const ReportFilter& filter) const {
  SalesDetailTotals totals;
  db_.read([&](Conn& conn) {
    Stmt stmt(conn,
              "SELECT COUNT(*),"
              " SUM(CASE WHEN h.doc_type = 'SAL_RET' THEN -l.qty ELSE l.qty END),"
              " SUM(CASE WHEN h.doc_type = 'SAL_RET' THEN -l.amount_cents"
              "          ELSE l.amount_cents END),"
              " -SUM(COALESCE(s.amount_cents, 0))"
              " FROM doc_header h"
              " JOIN doc_line l ON l.doc_id = h.id"
              " LEFT JOIN stock_ledger s ON s.doc_id = h.id AND s.doc_line_id = l.id"
              "   AND s.biz_type = h.doc_type"
              " WHERE h.doc_type IN ('SAL_OUT', 'SAL_RET') AND h.status = 'APPROVED'"
              "   AND (? = '' OR h.doc_date >= ?)"
              "   AND (? = '' OR h.doc_date <= ?)"
              "   AND (? = 0 OR h.customer_id = ?)"
              "   AND (? = 0 OR l.item_id = ?)"
              "   AND (? = 0 OR h.warehouse_id = ?)"
              "   AND (? = 0 OR h.salesperson_id = ?);");
    stmt.bind(1, filter.from)
        .bind(2, filter.from)
        .bind(3, filter.to)
        .bind(4, filter.to)
        .bind(5, filter.customer_id)
        .bind(6, filter.customer_id)
        .bind(7, filter.item_id)
        .bind(8, filter.item_id)
        .bind(9, filter.warehouse_id)
        .bind(10, filter.warehouse_id)
        .bind(11, filter.salesperson_id)
        .bind(12, filter.salesperson_id);
    if (stmt.step()) {
      totals.rows = stmt.i64(0);
      totals.qty = stmt.i64(1);
      totals.amount_cents = stmt.i64(2);
      totals.cost_cents = stmt.i64(3);
      totals.profit_cents = totals.amount_cents - totals.cost_cents;
    }
  });
  return totals;
}

DashboardResult ReportService::dashboard(std::string_view today) const {  DashboardResult result;
  result.today = std::string(today);
  result.month_start = result.today.size() >= 7 ? result.today.substr(0, 7) + "-01" : "";
  db_.read([&](Conn& conn) {
    const auto sales_range = [&](const std::string& from, const std::string& to,
                                 std::int64_t* sales, std::int64_t* returns,
                                 std::int64_t* cost) {
      Stmt stmt(conn,
                "SELECT"
                " SUM(CASE WHEN h.doc_type = 'SAL_OUT' THEN l.amount_cents ELSE 0 END),"
                " SUM(CASE WHEN h.doc_type = 'SAL_RET' THEN l.amount_cents ELSE 0 END),"
                " -SUM(COALESCE(s.amount_cents, 0))"
                " FROM doc_header h"
                " JOIN doc_line l ON l.doc_id = h.id"
                " LEFT JOIN stock_ledger s ON s.doc_id = h.id AND s.doc_line_id = l.id"
                "   AND s.biz_type = h.doc_type"
                " WHERE h.doc_type IN ('SAL_OUT', 'SAL_RET') AND h.status = 'APPROVED'"
                "   AND h.doc_date >= ? AND h.doc_date <= ?;");
      stmt.bind(1, from).bind(2, to);
      if (stmt.step()) {
        *sales = stmt.i64(0);
        *returns = stmt.i64(1);
        *cost = stmt.i64(2);
      }
    };
    sales_range(result.today, result.today, &result.today_sales_cents,
                &result.today_return_cents, &result.today_cost_cents);
    sales_range(result.month_start, result.today, &result.month_sales_cents,
                &result.month_return_cents, &result.month_cost_cents);
    result.today_profit_cents =
        result.today_sales_cents - result.today_return_cents - result.today_cost_cents;
    result.month_profit_cents =
        result.month_sales_cents - result.month_return_cents - result.month_cost_cents;
    {
      Stmt stmt(conn, "SELECT COALESCE(SUM(amount_cents), 0) FROM stock_balance;");
      if (stmt.step()) result.stock_value_cents = stmt.i64(0);
    }
    {
      Stmt stmt(conn,
                // 欠款按 partner 维度归集：历史 C:/S: 与合并前的 P: 都随 merged_into 并到保留档案。
                "WITH RECURSIVE merge_chain(src_id, root_id) AS ("
                "  SELECT id, id FROM partner WHERE merged_into = 0"
                "  UNION ALL SELECT p.id, m.root_id FROM partner p"
                "    JOIN merge_chain m ON p.merged_into = m.src_id),"
                " key_dim(key, dim) AS ("
                "  SELECT 'P:' || src_id, 'P:' || root_id FROM merge_chain"
                "  UNION ALL SELECT 'C:' || c.id, 'P:' || COALESCE(mc.root_id, c.id)"
                "    FROM customer c LEFT JOIN merge_chain mc ON mc.src_id = c.id"
                "  UNION ALL SELECT 'S:' || m.legacy_id, 'P:' || COALESCE(mc.root_id, m.partner_id)"
                "    FROM partner_legacy_map m LEFT JOIN merge_chain mc ON mc.src_id = m.partner_id)"
                " SELECT CASE WHEN COALESCE(d.dim, e.partner_key) LIKE 'P:%'"
                "         THEN CAST(substr(COALESCE(d.dim, e.partner_key), 3) AS INTEGER)"
                "         ELSE 0 END AS partner_id,"
                " COALESCE(NULLIF(MAX(p.name), ''), MAX(e.partner_name), '未指定客户'),"
                " SUM(e.amount_cents - e.settled_cents)"
                " FROM ar_ap_entry e"
                " LEFT JOIN key_dim d ON d.key = e.partner_key"
                " LEFT JOIN partner p ON p.id = CASE"
                "   WHEN COALESCE(d.dim, e.partner_key) LIKE 'P:%'"
                "   THEN CAST(substr(COALESCE(d.dim, e.partner_key), 3) AS INTEGER) ELSE 0 END"
                " WHERE e.direction = 1 AND e.status IN ('OPEN', 'PARTIAL')"
                " GROUP BY COALESCE(d.dim, e.partner_key)"
                " ORDER BY SUM(e.amount_cents - e.settled_cents) DESC"
                " LIMIT 10;");
      while (stmt.step()) {
        DashboardDebtor debtor;
        debtor.partner_id = stmt.i64(0);
        debtor.name = stmt.text(1);
        debtor.outstanding_cents = stmt.i64(2);
        result.top_debtors.push_back(std::move(debtor));
      }
    }
  });
  return result;
}

}  // namespace xiaotu
