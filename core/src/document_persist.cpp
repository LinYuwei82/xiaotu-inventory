// 单据持久化：document.cpp / document_validate.cpp / document_post.cpp 的 SQL 唯一出口。

#include "document_internal.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "xiaotu/audit.h"
#include "xiaotu/crud.h"
#include "xiaotu/error.h"
#include "xiaotu/ids.h"
#include "xiaotu/partner_resolve.h"
#include "xiaotu/qty.h"

namespace xiaotu::document_internal {
namespace {

// LIKE 模糊匹配的转义：关键字里的 %、_ 与反斜杠按字面处理，
// SQL 侧统一带 ESCAPE '\'。
std::string like_escape(std::string_view value) {
  std::string escaped;
  escaped.reserve(value.size() + 8);
  for (const char ch : value) {
    if (ch == '\\' || ch == '%' || ch == '_') escaped.push_back('\\');
    escaped.push_back(ch);
  }
  return escaped;
}

// 列表筛选状态别名：前端用 draft / approved / reversed，库内是 DRAFT / APPROVED / VOIDED。
// 返回空串表示不过滤；其余未知值直接拒绝，避免静默返回全量。
std::string status_filter_code(std::string_view status) {
  if (status.empty() || status == "all") return {};
  if (status == "draft") return "DRAFT";
  if (status == "approved") return "APPROVED";
  if (status == "reversed") return "VOIDED";
  throw AppError("INVALID_INPUT", "未知单据状态筛选: " + std::string(status));
}

struct SqlBind {
  bool is_text = false;
  std::string text;
  std::int64_t number = 0;
};

// 整数分四舍五入（远离 0），全程不引入浮点。
std::int64_t div_round(std::int64_t numerator, std::int64_t denominator) {
  if (denominator <= 0) return 0;
  return numerator >= 0 ? (numerator + denominator / 2) / denominator
                        : -((-numerator + denominator / 2) / denominator);
}

// 行税额：逐行计算再汇总，保证每一行「净额 + 税额 = 价税合计」精确成立。
// - 单价不含税：净额 = 金额，税额 = 金额 × 税率；
// - 单价含税：价税合计 = 金额，税额 = 价税合计 × 税率 ÷ (1 + 税率)，净额 = 差额。
void compute_line_tax(std::int64_t amount_cents, std::int64_t rate_bp, bool includes_tax,
                      std::int64_t& net_cents, std::int64_t& tax_cents) {
  if (rate_bp <= 0) {
    net_cents = amount_cents;
    tax_cents = 0;
    return;
  }
  if (includes_tax) {
    tax_cents = div_round(amount_cents * rate_bp, 10000 + rate_bp);
    net_cents = amount_cents - tax_cents;
    return;
  }
  net_cents = amount_cents;
  tax_cents = div_round(amount_cents * rate_bp, 10000);
}

std::int64_t default_tax_rate(Conn& conn, std::int64_t item_id) {
  Stmt stmt(conn, "SELECT tax_rate_bp FROM item WHERE id = ?;");
  stmt.bind(1, item_id);
  if (!stmt.step()) return 0;
  return stmt.i64(0);
}

}  // namespace

std::int64_t DocumentRepository::document_count(Conn& conn) {
  std::int64_t current = 0;
  Stmt count(conn, "SELECT COUNT(*) FROM doc_header;");
  if (count.step()) {
    current = count.i64(0);
  }
  return current;
}

bool DocumentRepository::cost_basis_is_net(Conn& conn) {
  Stmt stmt(conn, "SELECT value FROM app_setting WHERE key = 'cost_basis';");
  return stmt.step() && stmt.text(0) == "NET";
}

bool DocumentRepository::allow_negative_stock(Conn& conn) {
  Stmt stmt(conn, "SELECT value FROM app_setting WHERE key = 'allow_negative_stock';");
  return stmt.step() && stmt.text(0) == "1";
}

bool DocumentRepository::warehouse_active(Conn& conn, std::int64_t warehouse_id) {
  Stmt warehouse(conn, "SELECT 1 FROM warehouse WHERE id = ? AND status = 1 AND is_deleted = 0;");
  warehouse.bind(1, warehouse_id);
  return warehouse.step();
}

void DocumentRepository::item_code_name(Conn& conn, std::int64_t item_id, std::string& code,
                                        std::string& name) {
  Stmt item(conn, "SELECT code, name FROM item WHERE id = ?;");
  item.bind(1, item_id);
  if (item.step()) {
    code = item.text(0);
    name = item.text(1);
  }
}

bool DocumentRepository::employee_name(Conn& conn, std::int64_t employee_id,
                                       std::string& name) {
  Stmt person(conn, "SELECT name FROM employee WHERE id = ? AND is_deleted = 0;");
  person.bind(1, employee_id);
  if (!person.step()) return false;
  name = person.text(0);
  return true;
}

bool DocumentRepository::archive_name(Conn& conn, bool customer,
                                      std::int64_t archive_id, std::string& name) {
  const char* table = customer ? "customer" : "supplier";
  Stmt partner(conn, std::string("SELECT name FROM ") + table +
                         " WHERE id = ? AND status = 1 AND is_deleted = 0;");
  partner.bind(1, archive_id);
  if (!partner.step()) return false;
  name = partner.text(0);
  return true;
}

bool DocumentRepository::item_active(Conn& conn, std::int64_t item_id) {
  Stmt item(conn, "SELECT 1 FROM item WHERE id = ? AND status = 1 AND is_deleted = 0;");
  item.bind(1, item_id);
  return item.step();
}

bool DocumentRepository::item_unit_decimals(Conn& conn, std::int64_t item_id,
                                            std::string& unit, int& decimals) {
  Stmt item(conn,
            "SELECT i.unit, COALESCE(u.qty_decimals, 0) FROM item i"
            " LEFT JOIN unit u ON u.id = i.unit_id"
            " WHERE i.id = ? AND i.status = 1 AND i.is_deleted = 0;");
  item.bind(1, item_id);
  if (!item.step()) return false;
  unit = item.text(0);
  decimals = static_cast<int>(item.i64(1));
  return true;
}

std::int64_t DocumentRepository::item_default_tax_rate(Conn& conn, std::int64_t item_id) {
  return default_tax_rate(conn, item_id);
}

std::int64_t DocumentRepository::credit_limit_for_partner(Conn& conn,
                                                          std::int64_t partner_id,
                                                          bool& found) {
  found = false;
  Stmt stmt(conn, "SELECT credit_limit_cents FROM partner WHERE id = ?;");
  stmt.bind(1, partner_id);
  if (!stmt.step()) return 0;
  found = true;
  return stmt.i64(0);
}

std::int64_t DocumentRepository::credit_limit_for_customer(Conn& conn,
                                                           std::int64_t customer_id,
                                                           bool& found) {
  found = false;
  Stmt stmt(conn, "SELECT credit_limit_cents FROM customer WHERE id = ? AND is_deleted = 0;");
  stmt.bind(1, customer_id);
  if (!stmt.step()) return 0;
  found = true;
  return stmt.i64(0);
}

std::int64_t DocumentRepository::merged_open_ar_ap_cents(Conn& conn,
                                                         std::int64_t seed_partner_id) {
  std::int64_t used = 0;
  Stmt stmt(conn,
            "WITH RECURSIVE merge_chain(id, depth) AS ("
            " SELECT ?, 0"
            " UNION ALL"
            " SELECT p.id, mc.depth + 1 FROM partner p JOIN merge_chain mc"
            " ON p.merged_into = mc.id AND mc.depth < 32)"
            " SELECT COALESCE(SUM(amount_cents - settled_cents), 0) FROM ar_ap_entry"
            " WHERE direction = 1 AND status IN ('OPEN', 'PARTIAL')"
            " AND partner_id IN (SELECT id FROM merge_chain);");
  stmt.bind(1, seed_partner_id);
  if (stmt.step()) used = stmt.i64(0);
  return used;
}

BalanceState DocumentRepository::read_balance(Conn& conn, std::int64_t warehouse_id,
                                              std::int64_t item_id) {
  BalanceState state;
  Stmt balance(conn,
               "SELECT qty, amount_cents FROM stock_balance WHERE warehouse_id = ? AND item_id = ?;");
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
void DocumentRepository::apply_balance_delta(Conn& conn, std::int64_t warehouse_id,
                                             std::int64_t item_id, std::int64_t delta_qty,
                                             std::int64_t delta_amount) {
  const BalanceState current = read_balance(conn, warehouse_id, item_id);
  const std::int64_t next_qty = current.qty + delta_qty;
  const std::int64_t next_amount = current.amount + delta_amount;
  // 数量为负是否允许由系统参数决定；金额为负始终拒绝（负库存只放行数量）。
  if ((next_qty < 0 && !allow_negative_stock(conn)) || next_amount < 0) {
    std::string code;
    std::string name;
    item_code_name(conn, item_id, code, name);
    const std::string label = code + " " + name;
    if (next_qty < 0) {
      throw AppError("STOCK_WOULD_NEGATIVE",
                     "结存数量不能为负：" + label + " 当前结存 " + qty_text(current.qty) +
                         "，本次变动 " + qty_text(delta_qty));
    }
    throw AppError("STOCK_WOULD_NEGATIVE",
                   "结存金额不能为负：" + label + " 当前结存 " +
                       std::to_string(current.amount) + " 分，本次变动 " +
                       std::to_string(delta_amount) + " 分");
  }

  // 写最终值而不是 `qty = qty + ?`：BEFORE INSERT 触发器在 UPSERT 冲突判定前
  // 就会看到待插入的负数增量，增量写法会被误伤。这里已持有写事务，先算后写无竞态。
  Stmt update(conn,
              "UPDATE stock_balance SET qty = ?, amount_cents = ?, updated_at = ?"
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
void DocumentRepository::write_move(Conn& conn, const std::string& biz_type,
                                    std::int64_t doc_id, std::int64_t line_id,
                                    std::int64_t warehouse_id, std::int64_t item_id,
                                    const std::string& biz_time, std::int64_t delta_qty,
                                    std::int64_t delta_amount) {
  Stmt ledger(conn,
              "INSERT INTO stock_ledger (id, doc_id, doc_line_id, biz_type, biz_time,"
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
void DocumentRepository::ensure_available(Conn& conn, std::int64_t warehouse_id,
                                          std::int64_t item_id, std::int64_t need) {
  const BalanceState balance = read_balance(conn, warehouse_id, item_id);
  if (balance.qty >= need) {
    return;
  }
  std::string code;
  std::string name;
  item_code_name(conn, item_id, code, name);
  throw AppError("STOCK_INSUFFICIENT", "库存不足：" + code + " " + name + " 可用 " +
                                          qty_text(balance.qty) + "，需出库 " +
                                          qty_text(need));
}

// 幂等键：同一个 request_id 只生成一张单据，重复提交返回首次创建的那张。
bool DocumentRepository::find_doc_by_request(Conn& conn, const std::string& request_id,
                                             std::int64_t& id, std::string& doc_no,
                                             std::int64_t& version) {
  if (request_id.empty()) return false;
  Stmt stmt(conn, "SELECT id, doc_no, version FROM doc_header WHERE request_id = ?;");
  stmt.bind(1, request_id);
  if (!stmt.step()) return false;
  id = stmt.i64(0);
  doc_no = stmt.text(1);
  version = stmt.i64(2);
  return true;
}

void DocumentRepository::insert_header(Conn& conn, std::int64_t id,
                                       const std::string& doc_no, std::string_view doc_type,
                                       PartnerKind partner_kind, const DocInput& input,
                                       std::int64_t warehouse_id,
                                       const ValidatedDoc& validated, bool approved,
                                       std::string_view order_status) {
  const AuditStamp stamp = audit_stamp();
  // partner_id 统一指向 partner 表：供应商本来就是 partner id；客户先按
  // partner_legacy_map 解析，必要时补建（与信用额度、应收同源）。
  // customer_id 继续保留客户档案 id，兼容历史查询与旧数据。
  std::int64_t archive_partner_id = input.partner_id;
  if (partner_kind == PartnerKind::Customer) {
    const std::int64_t mapped =
        find_partner_for_archive(conn, PartnerSide::Customer, input.partner_id);
    if (mapped > 0) archive_partner_id = mapped;
  }
  const std::int64_t customer_id = partner_kind == PartnerKind::Customer ? input.partner_id : 0;
  if (approved) {
    Stmt header(conn,
                "INSERT INTO doc_header (id, doc_no, doc_type, doc_date, warehouse_id,"
                " target_warehouse_id, partner_id, customer_id, customer, biz_category,"
                " salesperson_id, salesperson_name,"
                " status, order_status, total_qty, total_amount_cents, created_at, created_by,"
                " approved_at, approved_by, request_id, remark)"
                " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 'APPROVED', ?, ?, ?, ?, ?, ?, ?, ?, ?);");
    header.bind(1, id)
        .bind(2, doc_no)
        .bind(3, doc_type)
        .bind(4, validated.doc_date)
        .bind(5, warehouse_id)
        .bind(6, input.target_warehouse_id)
        .bind(7, archive_partner_id)
        .bind(8, customer_id)
        .bind(9, validated.partner)
        .bind(10, validated.biz_category)
        .bind(11, validated.salesperson_id)
        .bind(12, validated.salesperson_name)
        .bind(13, order_status)
        .bind(14, validated.total_qty)
        .bind(15, validated.total_amount)
        .bind(16, stamp.at)
        .bind(17, stamp.by)
        .bind(18, stamp.at)
        .bind(19, stamp.by)
        .bind(20, input.request_id)
        .bind(21, input.remark)
        .run();
    return;
  }

  Stmt header(conn,
              "INSERT INTO doc_header (id, doc_no, doc_type, doc_date, warehouse_id,"
              " target_warehouse_id, partner_id, customer_id, customer, biz_category,"
              " salesperson_id, salesperson_name,"
              " status, order_status, total_qty, total_amount_cents, created_at, created_by,"
              " approved_at, approved_by, request_id, remark)"
              " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 'DRAFT', ?, ?, ?, ?, ?, NULL, NULL, ?, ?);");
  header.bind(1, id)
      .bind(2, doc_no)
      .bind(3, doc_type)
      .bind(4, validated.doc_date)
      .bind(5, warehouse_id)
      .bind(6, input.target_warehouse_id)
      .bind(7, archive_partner_id)
      .bind(8, customer_id)
      .bind(9, validated.partner)
      .bind(10, validated.biz_category)
      .bind(11, validated.salesperson_id)
      .bind(12, validated.salesperson_name)
      .bind(13, order_status)
      .bind(14, validated.total_qty)
      .bind(15, validated.total_amount)
      .bind(16, stamp.at)
      .bind(17, stamp.by)
      .bind(18, input.request_id)
      .bind(19, input.remark)
      .run();
}

std::vector<std::int64_t> DocumentRepository::insert_lines(Conn& conn, std::int64_t doc_id,
                                                           std::vector<DocLineInput>& lines,
                                                           bool cost_adjust) {
  std::vector<std::int64_t> line_ids;
  line_ids.reserve(lines.size());
  std::int64_t line_no = 1;
  for (DocLineInput& line : lines) {
    const std::int64_t line_id = next_id();
    const std::int64_t amount = cost_adjust ? 0 : mul_qty_price(line.qty, line.price_cents);
    std::int64_t rate_bp = 0;
    std::int64_t net_cents = 0;
    std::int64_t tax_cents = 0;
    if (!cost_adjust) {
      rate_bp = line.tax_rate_bp >= 0 ? line.tax_rate_bp : default_tax_rate(conn, line.item_id);
      compute_line_tax(amount, rate_bp, line.price_includes_tax, net_cents, tax_cents);
      // 回写解析后的税额，审核时按口径取净额无需再查一次默认税率。
      line.tax_rate_bp = rate_bp;
      line.net_cents = net_cents;
      line.tax_cents = tax_cents;
    }
    Stmt insert_line(conn,
                     "INSERT INTO doc_line (id, doc_id, line_no, item_id, qty, price_cents,"
                     " amount_cents, source_order_line_id, warehouse_id, adjust_cents,"
                     " adjust_reason, tax_rate_bp, price_includes_tax, net_cents, tax_cents)"
                     " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
    insert_line.bind(1, line_id)
        .bind(2, doc_id)
        .bind(3, line_no)
        .bind(4, line.item_id)
        .bind(5, line.qty)
        .bind(6, line.price_cents)
        .bind(7, amount)
        .bind(8, line.source_order_line_id)
        .bind(9, cost_adjust ? line.warehouse_id : 0)
        .bind(10, cost_adjust ? line.adjust_cents : 0)
        .bind(11, cost_adjust ? line.adjust_reason : std::string{})
        .bind(12, rate_bp)
        .bind(13, static_cast<std::int64_t>(line.price_includes_tax ? 1 : 0))
        .bind(14, net_cents)
        .bind(15, tax_cents)
        .run();
    line_ids.push_back(line_id);
    ++line_no;
  }
  return line_ids;
}

void DocumentRepository::bump_header_version(Conn& conn, std::int64_t doc_id) {
  // 新建即审核：版本从 0 走到 1，与「审核成功 version+1」保持一致。
  Stmt bump(conn, "UPDATE doc_header SET version = 1 WHERE id = ?;");
  bump.bind(1, doc_id).run();
}

// 审核时生成往来台账：销售应收、采购应付，退货为负数（红字）。
void DocumentRepository::insert_ar_ap_entry(Conn& conn,
                                            const DocumentDefinition& definition,
                                            const DocInput& input,
                                            const ValidatedDoc& validated, std::int64_t doc_id,
                                            const std::string& doc_no) {
  const std::int64_t amount =
      definition.finance_red ? -validated.total_amount : validated.total_amount;
  const std::string partner_key = validated.partner_key;
  Stmt stmt(conn,
            "INSERT INTO ar_ap_entry (id, doc_id, doc_no, doc_type, direction, partner_id,"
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
bool DocumentRepository::find_open_ar_ap_entry(Conn& conn, std::int64_t doc_id,
                                               std::int64_t& entry_id,
                                               std::int64_t& settled) {
  entry_id = 0;
  settled = 0;
  Stmt query(conn,
             "SELECT id, settled_cents FROM ar_ap_entry"
             " WHERE doc_id = ? AND status <> 'VOIDED' LIMIT 1;");
  query.bind(1, doc_id);
  if (!query.step()) return false;
  entry_id = query.i64(0);
  settled = query.i64(1);
  return true;
}

void DocumentRepository::mark_ar_ap_voided(Conn& conn, std::int64_t entry_id) {
  Stmt update(conn, "UPDATE ar_ap_entry SET status = 'VOIDED' WHERE id = ?;");
  update.bind(1, entry_id).run();
}

// 反审核销售出库单时，把来源订单行的已转数量退回去；订单状态按剩余量重算。
std::vector<OrderLineLink> DocumentRepository::load_order_links(Conn& conn,
                                                                std::int64_t doc_id) {
  std::vector<OrderLineLink> links;
  Stmt stmt(conn,
            "SELECT source_order_line_id, qty FROM doc_line"
            " WHERE doc_id = ? AND source_order_line_id > 0;");
  stmt.bind(1, doc_id);
  while (stmt.step()) {
    links.push_back(OrderLineLink{stmt.i64(0), stmt.i64(1)});
  }
  return links;
}

void DocumentRepository::decrease_converted_qty(Conn& conn, std::int64_t order_line_id,
                                                std::int64_t qty) {
  Stmt dec(conn, "UPDATE doc_line SET converted_qty = MAX(converted_qty - ?, 0) WHERE id = ?;");
  dec.bind(1, qty).bind(2, order_line_id).run();
}

bool DocumentRepository::line_owner_doc_id(Conn& conn, std::int64_t line_id,
                                           std::int64_t& doc_id) {
  Stmt order(conn, "SELECT doc_id FROM doc_line WHERE id = ?;");
  order.bind(1, line_id);
  if (!order.step()) return false;
  doc_id = order.i64(0);
  return true;
}

bool DocumentRepository::find_order_status(Conn& conn, std::int64_t doc_id,
                                           std::string& status) {
  Stmt stmt(conn, "SELECT order_status FROM doc_header WHERE id = ?;");
  stmt.bind(1, doc_id);
  if (!stmt.step()) return false;
  status = stmt.text(0);
  return true;
}

std::int64_t DocumentRepository::count_unconverted_lines(Conn& conn, std::int64_t order_id) {
  std::int64_t remaining = 0;
  Stmt stmt(conn, "SELECT COUNT(*) FROM doc_line WHERE doc_id = ? AND converted_qty < qty;");
  stmt.bind(1, order_id);
  if (stmt.step()) remaining = stmt.i64(0);
  return remaining;
}

void DocumentRepository::update_order_status(Conn& conn, std::int64_t order_id,
                                             std::string_view status) {
  Stmt update(conn, "UPDATE doc_header SET order_status = ? WHERE id = ?;");
  update.bind(1, status).bind(2, order_id).run();
}

void DocumentRepository::read_draft_header(Conn& conn, std::int64_t doc_id,
                                           DocHeaderState& state) {
  Stmt header(conn, "SELECT status, doc_type, doc_no, version FROM doc_header WHERE id = ?;");
  header.bind(1, doc_id);
  if (!header.step()) {
    throw AppError("NOT_FOUND", "单据不存在");
  }
  state.status = header.text(0);
  state.doc_type = header.text(1);
  state.doc_no = header.text(2);
  state.version = header.i64(3);
}

void DocumentRepository::read_delete_draft_header(Conn& conn, std::int64_t doc_id,
                                                  DocHeaderState& state) {
  Stmt header(conn, "SELECT status, doc_no, version FROM doc_header WHERE id = ?;");
  header.bind(1, doc_id);
  if (!header.step()) {
    throw AppError("NOT_FOUND", "单据不存在");
  }
  state.status = header.text(0);
  state.doc_no = header.text(1);
  state.version = header.i64(2);
}

void DocumentRepository::update_draft_header(Conn& conn, std::int64_t doc_id,
                                             const DocInput& input,
                                             const ValidatedDoc& validated,
                                             PartnerKind partner_kind) {
  const std::string guard = input.version >= 0 ? " AND version = ?" : "";
  Stmt update(conn,
              "UPDATE doc_header SET doc_date = ?, warehouse_id = ?, target_warehouse_id = ?,"
              " partner_id = ?, customer_id = ?, customer = ?, biz_category = ?,"
              " salesperson_id = ?, salesperson_name = ?, total_qty = ?,"
              " total_amount_cents = ?, remark = ?, version = version + 1 WHERE id = ?" +
                  guard + ";");
  const std::int64_t supplier_id = partner_kind == PartnerKind::Supplier ? input.partner_id : 0;
  const std::int64_t customer_id = partner_kind == PartnerKind::Customer ? input.partner_id : 0;
  update.bind(1, validated.doc_date)
      .bind(2, input.warehouse_id)
      .bind(3, input.target_warehouse_id)
      .bind(4, supplier_id)
      .bind(5, customer_id)
      .bind(6, validated.partner)
      .bind(7, validated.biz_category)
      .bind(8, validated.salesperson_id)
      .bind(9, validated.salesperson_name)
      .bind(10, validated.total_qty)
      .bind(11, validated.total_amount)
      .bind(12, input.remark)
      .bind(13, doc_id);
  if (input.version >= 0) {
    update.bind(14, input.version);
  }
  update.run();
  if (conn.changes() == 0) {
    throw AppError("VERSION_CONFLICT", "单据已被他人修改，请刷新后重试");
  }
}

void DocumentRepository::delete_doc_lines(Conn& conn, std::int64_t doc_id) {
  Stmt lines(conn, "DELETE FROM doc_line WHERE doc_id = ?;");
  lines.bind(1, doc_id).run();
}

void DocumentRepository::delete_header_guarded(Conn& conn, std::int64_t doc_id,
                                               std::int64_t expected_version) {
  Stmt header(conn, "DELETE FROM doc_header WHERE id = ? AND version = ?;");
  header.bind(1, doc_id).bind(2, expected_version).run();
  if (conn.changes() == 0) {
    throw AppError("VERSION_CONFLICT", "单据已被他人修改，请刷新后重试");
  }
}

void DocumentRepository::delete_header(Conn& conn, std::int64_t doc_id) {
  Stmt header(conn, "DELETE FROM doc_header WHERE id = ?;");
  header.bind(1, doc_id).run();
}

void DocumentRepository::read_approve_header(Conn& conn, std::int64_t doc_id,
                                             DocHeaderState& state) {
  Stmt header(conn,
              "SELECT doc_type, status, warehouse_id, doc_date, customer, partner_id, doc_no,"
              " target_warehouse_id, customer_id, biz_category, salesperson_id, version"
              " FROM doc_header WHERE id = ?;");
  header.bind(1, doc_id);
  if (!header.step()) {
    throw AppError("NOT_FOUND", "单据不存在");
  }
  state.doc_type = header.text(0);
  state.status = header.text(1);
  state.warehouse_id = header.i64(2);
  state.doc_date = header.text(3);
  state.customer = header.text(4);
  state.partner_id = header.i64(5);
  state.doc_no = header.text(6);
  state.target_warehouse_id = header.i64(7);
  state.customer_id = header.i64(8);
  state.biz_category = header.text(9);
  state.salesperson_id = header.i64(10);
  state.version = header.i64(11);
}

std::vector<std::int64_t> DocumentRepository::load_lines_for_approve(
    Conn& conn, std::int64_t doc_id, std::vector<DocLineInput>& lines) {
  std::vector<std::int64_t> line_ids;
  Stmt stmt(conn,
            "SELECT id, item_id, qty, price_cents, warehouse_id, adjust_cents,"
            " adjust_reason, tax_rate_bp, price_includes_tax, net_cents"
            " FROM doc_line WHERE doc_id = ? ORDER BY line_no;");
  stmt.bind(1, doc_id);
  while (stmt.step()) {
    line_ids.push_back(stmt.i64(0));
    lines.push_back(DocLineInput{.item_id = stmt.i64(1),
                                 .qty = stmt.i64(2),
                                 .price_cents = stmt.i64(3),
                                 .warehouse_id = stmt.i64(4),
                                 .adjust_cents = stmt.i64(5),
                                 .adjust_reason = stmt.text(6),
                                 .tax_rate_bp = stmt.i64(7),
                                 .price_includes_tax = stmt.i64(8) != 0,
                                 .net_cents = stmt.i64(9)});
  }
  return line_ids;
}

void DocumentRepository::approve_header(Conn& conn, std::int64_t doc_id,
                                        const ValidatedDoc& validated,
                                        std::string_view approved_at,
                                        std::string_view approved_by,
                                        std::int64_t expected_version) {
  const std::string guard = expected_version >= 0 ? " AND version = ?" : "";
  Stmt update(conn,
              "UPDATE doc_header SET status = 'APPROVED', total_qty = ?, total_amount_cents = ?,"
              " salesperson_id = ?, salesperson_name = ?, approved_at = ?, approved_by = ?,"
              " version = version + 1 WHERE id = ?" +
                  guard + ";");
  update.bind(1, validated.total_qty)
      .bind(2, validated.total_amount)
      .bind(3, validated.salesperson_id)
      .bind(4, validated.salesperson_name)
      .bind(5, approved_at)
      .bind(6, approved_by)
      .bind(7, doc_id);
  if (expected_version >= 0) {
    update.bind(8, expected_version);
  }
  update.run();
  if (conn.changes() == 0) {
    throw AppError("VERSION_CONFLICT", "单据已被他人修改，请刷新后重试");
  }
}

void DocumentRepository::confirm_order(Conn& conn, std::int64_t doc_id) {
  // 订单的「审核」即确认；确认后不可再改单，只能转出库或关闭。
  Stmt confirm(conn, "UPDATE doc_header SET order_status = 'CONFIRMED' WHERE id = ?;");
  confirm.bind(1, doc_id).run();
}

void DocumentRepository::close_order_status(Conn& conn, std::int64_t doc_id) {
  Stmt update(conn, "UPDATE doc_header SET order_status = 'CLOSED' WHERE id = ?;");
  update.bind(1, doc_id).run();
}

void DocumentRepository::read_reverse_header(Conn& conn, std::int64_t doc_id,
                                             DocHeaderState& state) {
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

std::vector<LedgerRow> DocumentRepository::load_ledger_rows(Conn& conn, std::int64_t doc_id,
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

void DocumentRepository::insert_reverse_ledger(Conn& conn, std::int64_t doc_id,
                                               const LedgerRow& row,
                                               const std::string& biz_type) {
  Stmt ledger(conn,
              "INSERT INTO stock_ledger (id, doc_id, doc_line_id, biz_type, biz_time,"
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

void DocumentRepository::void_header(Conn& conn, std::int64_t doc_id,
                                     std::int64_t expected_version) {
  const std::string guard = expected_version >= 0 ? " AND version = ?" : "";
  Stmt update(conn,
              "UPDATE doc_header SET status = 'VOIDED', version = version + 1 WHERE id = ?" +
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

void DocumentRepository::load_detail_header(Conn& conn, std::int64_t doc_id,
                                            DocDetail& detail) {
  Stmt header(conn,
              "SELECT id, doc_no, doc_type, doc_date, warehouse_id, target_warehouse_id,"
              " partner_id, customer_id, customer, status, order_status, total_qty,"
              " total_amount_cents, biz_category, salesperson_id, salesperson_name, version,"
              " remark"
              " FROM doc_header WHERE id = ?;");
  header.bind(1, doc_id);
  if (!header.step()) {
    throw AppError("NOT_FOUND", "单据不存在");
  }
  detail.id = header.i64(0);
  detail.doc_no = header.text(1);
  detail.doc_type = header.text(2);
  detail.doc_date = header.text(3);
  detail.warehouse_id = header.i64(4);
  detail.target_warehouse_id = header.i64(5);
  const std::int64_t supplier_id = header.i64(6);
  const std::int64_t customer_id = header.i64(7);
  detail.partner = header.text(8);
  detail.status = header.text(9);
  detail.order_status = header.text(10);
  detail.total_qty = header.i64(11);
  detail.total_amount_cents = header.i64(12);
  detail.biz_category = header.text(13);
  detail.salesperson_id = header.i64(14);
  detail.salesperson_name = header.text(15);
  detail.version = header.i64(16);
  detail.remark = header.text(17);
  const DocumentDefinition* definition = find_document_definition(detail.doc_type);
  detail.partner_id = definition != nullptr && definition->partner_kind == PartnerKind::Customer
                          ? customer_id
                          : supplier_id;
}

void DocumentRepository::load_detail_lines(Conn& conn, std::int64_t doc_id,
                                           std::vector<DocLineInput>& lines) {
  Stmt stmt(conn,
            "SELECT id, item_id, qty, price_cents, converted_qty, source_order_line_id,"
            " warehouse_id, adjust_cents, adjust_reason, tax_rate_bp, price_includes_tax,"
            " net_cents, tax_cents"
            " FROM doc_line WHERE doc_id = ? ORDER BY line_no;");
  stmt.bind(1, doc_id);
  while (stmt.step()) {
    lines.push_back(DocLineInput{.item_id = stmt.i64(1),
                                 .qty = stmt.i64(2),
                                 .price_cents = stmt.i64(3),
                                 .id = stmt.i64(0),
                                 .converted_qty = stmt.i64(4),
                                 .warehouse_id = stmt.i64(6),
                                 .adjust_cents = stmt.i64(7),
                                 .adjust_reason = stmt.text(8),
                                 .source_order_line_id = stmt.i64(5),
                                 .tax_rate_bp = stmt.i64(9),
                                 .price_includes_tax = stmt.i64(10) != 0,
                                 .net_cents = stmt.i64(11),
                                 .tax_cents = stmt.i64(12)});
  }
}

std::vector<DocSummary> DocumentRepository::load_doc_summaries(Conn& conn,
                                                              std::string_view doc_type,
                                                              int limit) {
  std::vector<DocSummary> documents;
  Stmt stmt(conn,
            "SELECT h.id, h.doc_no, h.doc_date, w.name, h.customer, h.total_qty,"
            " h.total_amount_cents, h.status, h.order_status, h.created_at,"
            " COALESCE((SELECT SUM(converted_qty) FROM doc_line WHERE doc_id = h.id), 0),"
            " h.biz_category, h.salesperson_id, h.salesperson_name, h.version, h.remark"
            " FROM doc_header h JOIN warehouse w ON w.id = h.warehouse_id"
            " WHERE h.doc_type = ? ORDER BY h.id DESC LIMIT ?;");
  stmt.bind(1, doc_type).bind(2, static_cast<std::int64_t>(limit));
  while (stmt.step()) {
    DocSummary summary;
    summary.id = stmt.i64(0);
    summary.doc_no = stmt.text(1);
    summary.doc_date = stmt.text(2);
    summary.warehouse_name = stmt.text(3);
    summary.customer = stmt.text(4);
    summary.total_qty = stmt.i64(5);
    summary.total_amount_cents = stmt.i64(6);
    summary.status = stmt.text(7);
    summary.order_status = stmt.text(8);
    summary.created_at = stmt.text(9);
    summary.converted_qty = stmt.i64(10);
    summary.biz_category = stmt.text(11);
    summary.salesperson_id = stmt.i64(12);
    summary.salesperson_name = stmt.text(13);
    summary.version = stmt.i64(14);
    summary.remark = stmt.text(15);
    documents.push_back(std::move(summary));
  }
  return documents;
}

void DocumentRepository::load_doc_page(Conn& conn, const DocListQuery& query, int page_size,
                                       std::int64_t offset, DocListPage& result) {
  std::string where = " WHERE h.doc_type = ?";
  std::vector<SqlBind> binds;
  binds.push_back(SqlBind{.is_text = true, .text = query.doc_type});
  if (!query.keyword.empty()) {
    const std::string pattern = "%" + like_escape(query.keyword) + "%";
    where +=
        " AND (h.doc_no LIKE ? ESCAPE '\\' OR h.customer LIKE ? ESCAPE '\\'"
        " OR h.salesperson_name LIKE ? ESCAPE '\\' OR h.remark LIKE ? ESCAPE '\\')";
    for (int i = 0; i < 4; ++i) {
      binds.push_back(SqlBind{.is_text = true, .text = pattern});
    }
  }
  if (!query.date_from.empty() && !query.date_to.empty()) {
    where += " AND h.doc_date BETWEEN ? AND ?";
    binds.push_back(SqlBind{.is_text = true, .text = query.date_from});
    binds.push_back(SqlBind{.is_text = true, .text = query.date_to});
  } else if (!query.date_from.empty()) {
    where += " AND h.doc_date >= ?";
    binds.push_back(SqlBind{.is_text = true, .text = query.date_from});
  } else if (!query.date_to.empty()) {
    where += " AND h.doc_date <= ?";
    binds.push_back(SqlBind{.is_text = true, .text = query.date_to});
  }
  const std::string status = status_filter_code(query.status);
  if (!status.empty()) {
    where += " AND h.status = ?";
    binds.push_back(SqlBind{.is_text = true, .text = status});
  }
  if (query.amount_min_cents > 0) {
    where += " AND h.total_amount_cents >= ?";
    binds.push_back(SqlBind{.number = query.amount_min_cents});
  }
  if (query.amount_max_cents > 0) {
    where += " AND h.total_amount_cents <= ?";
    binds.push_back(SqlBind{.number = query.amount_max_cents});
  }

  const auto bind_where = [&binds](Stmt& stmt) {
    std::int64_t index = 1;
    for (const SqlBind& bind : binds) {
      if (bind.is_text) {
        stmt.bind(index++, bind.text);
      } else {
        stmt.bind(index++, bind.number);
      }
    }
    return index;
  };

  {
    Stmt totals(conn,
                "SELECT COUNT(*), COALESCE(SUM(h.total_amount_cents), 0)"
                " FROM doc_header h" +
                    where + ";");
    std::int64_t index = 1;
    for (const SqlBind& bind : binds) {
      if (bind.is_text) {
        totals.bind(index++, bind.text);
      } else {
        totals.bind(index++, bind.number);
      }
    }
    if (totals.step()) {
      result.total_count = totals.i64(0);
      result.total_amount_cents = totals.i64(1);
    }
  }
  {
    Stmt stmt(conn,
              "SELECT h.id, h.doc_no, h.doc_date, w.name, h.customer, h.total_qty,"
              " h.total_amount_cents, h.status, h.order_status, h.created_at,"
              " COALESCE((SELECT SUM(converted_qty) FROM doc_line WHERE doc_id = h.id), 0),"
              " h.biz_category, h.salesperson_id, h.salesperson_name, h.version, h.remark"
              " FROM doc_header h JOIN warehouse w ON w.id = h.warehouse_id" +
                  where + " ORDER BY h.id DESC LIMIT ? OFFSET ?;");
    const std::int64_t next = bind_where(stmt);
    stmt.bind(next, static_cast<std::int64_t>(page_size)).bind(next + 1, offset);
    while (stmt.step()) {
      DocSummary summary;
      summary.id = stmt.i64(0);
      summary.doc_no = stmt.text(1);
      summary.doc_date = stmt.text(2);
      summary.warehouse_name = stmt.text(3);
      summary.customer = stmt.text(4);
      summary.total_qty = stmt.i64(5);
      summary.total_amount_cents = stmt.i64(6);
      summary.status = stmt.text(7);
      summary.order_status = stmt.text(8);
      summary.created_at = stmt.text(9);
      summary.converted_qty = stmt.i64(10);
      summary.biz_category = stmt.text(11);
      summary.salesperson_id = stmt.i64(12);
      summary.salesperson_name = stmt.text(13);
      summary.version = stmt.i64(14);
      summary.remark = stmt.text(15);
      result.rows.push_back(std::move(summary));
    }
  }
}

void DocumentRepository::read_order_header(Conn& conn, std::int64_t order_id,
                                           OrderHeaderState& state) {
  Stmt header(conn,
              "SELECT doc_type, status, order_status, doc_no, warehouse_id, customer_id,"
              " partner_id, customer, salesperson_id, remark FROM doc_header WHERE id = ?;");
  header.bind(1, order_id);
  if (!header.step()) {
    throw AppError("NOT_FOUND", "订单不存在");
  }
  state.doc_type = header.text(0);
  state.status = header.text(1);
  state.order_status = header.text(2);
  state.doc_no = header.text(3);
  state.warehouse_id = header.i64(4);
  state.customer_id = header.i64(5);
  state.partner_id = header.i64(6);
  state.customer = header.text(7);
  state.salesperson_id = header.i64(8);
  state.remark = header.text(9);
}

std::vector<OrderLineRow> DocumentRepository::load_order_lines(Conn& conn,
                                                              std::int64_t order_id) {
  std::vector<OrderLineRow> order_lines;
  Stmt lines(conn,
             "SELECT id, item_id, qty, price_cents, converted_qty FROM doc_line"
             " WHERE doc_id = ? ORDER BY line_no;");
  lines.bind(1, order_id);
  while (lines.step()) {
    order_lines.push_back(OrderLineRow{lines.i64(0), lines.i64(1), lines.i64(2), lines.i64(3),
                                       lines.i64(4)});
  }
  return order_lines;
}

void DocumentRepository::increment_converted_qty(Conn& conn, std::int64_t order_line_id,
                                                 std::int64_t qty) {
  Stmt increment(conn, "UPDATE doc_line SET converted_qty = converted_qty + ? WHERE id = ?;");
  increment.bind(1, qty).bind(2, order_line_id).run();
}

void DocumentRepository::read_close_order_header(Conn& conn, std::int64_t order_id,
                                                 OrderHeaderState& state) {
  Stmt header(conn,
              "SELECT doc_type, status, order_status, doc_no FROM doc_header WHERE id = ?;");
  header.bind(1, order_id);
  if (!header.step()) {
    throw AppError("NOT_FOUND", "订单不存在");
  }
  state.doc_type = header.text(0);
  state.status = header.text(1);
  state.order_status = header.text(2);
  state.doc_no = header.text(3);
}

}  // namespace xiaotu::document_internal
