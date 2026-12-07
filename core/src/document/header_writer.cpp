// 单据幂等查询、表头/明细写入与版本初始化。税额规则只在本 TU 使用。

#include "document_writer.h"

#include "archive_store.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "xiaotu/audit.h"
#include "xiaotu/crud.h"
#include "xiaotu/db.h"
#include "xiaotu/ids.h"
#include "xiaotu/partner_resolve.h"
#include "xiaotu/qty.h"

namespace xiaotu::document_internal::document_writer {
namespace {

// 整数分四舍五入（远离 0），全程不引入浮点。
std::int64_t div_round(std::int64_t numerator, std::int64_t denominator) {
  if (denominator <= 0)
    return 0;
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

void bind_header_base(Stmt& header, std::int64_t id, const std::string& doc_no,
                      std::string_view doc_type, std::int64_t target_warehouse_id,
                      std::int64_t warehouse_id, const ValidatedDoc& validated,
                      std::int64_t archive_partner_id, std::int64_t customer_id) {
  header.bind(1, id)
      .bind(2, doc_no)
      .bind(3, doc_type)
      .bind(4, validated.doc_date)
      .bind(5, warehouse_id)
      .bind(6, target_warehouse_id)
      .bind(7, archive_partner_id)
      .bind(8, customer_id)
      .bind(9, validated.partner)
      .bind(10, validated.biz_category)
      .bind(11, validated.salesperson_id)
      .bind(12, validated.salesperson_name);
}

} // namespace

std::int64_t document_count(Conn& conn) {
  std::int64_t current = 0;
  Stmt count(conn, "SELECT COUNT(*) FROM doc_header;");
  if (count.step()) {
    current = count.i64(0);
  }
  return current;
}

// 幂等键：同一个 request_id 只生成一张单据，重复提交返回首次创建的那张。
bool find_doc_by_request(Conn& conn, const std::string& request_id, std::int64_t& id,
                         std::string& doc_no, std::int64_t& version) {
  if (request_id.empty())
    return false;
  Stmt stmt(conn, "SELECT id, doc_no, version FROM doc_header WHERE request_id = ?;");
  stmt.bind(1, request_id);
  if (!stmt.step())
    return false;
  id = stmt.i64(0);
  doc_no = stmt.text(1);
  version = stmt.i64(2);
  return true;
}

void insert_header(Conn& conn, std::int64_t id, const std::string& doc_no,
                   std::string_view doc_type, PartnerKind partner_kind, const DocInput& input,
                   std::int64_t warehouse_id, const ValidatedDoc& validated, bool approved,
                   std::string_view order_status) {
  const AuditStamp stamp = audit_stamp();
  // partner_id 统一指向 partner 表：供应商本来就是 partner id；客户先按
  // partner_legacy_map 解析，必要时补建（与信用额度、应收同源）。
  // customer_id 继续保留客户档案 id，兼容历史查询与旧数据。
  std::int64_t archive_partner_id = input.partner_id;
  if (partner_kind == PartnerKind::Customer) {
    const std::int64_t mapped =
        find_partner_for_archive(conn, PartnerSide::Customer, input.partner_id);
    if (mapped > 0)
      archive_partner_id = mapped;
  }
  const std::int64_t customer_id = partner_kind == PartnerKind::Customer ? input.partner_id : 0;
  if (approved) {
    Stmt header(
        conn,
        "INSERT INTO doc_header (id, doc_no, doc_type, doc_date, warehouse_id,"
        " target_warehouse_id, partner_id, customer_id, customer, biz_category,"
        " salesperson_id, salesperson_name,"
        " status, order_status, total_qty, total_amount_cents, created_at, created_by,"
        " approved_at, approved_by, request_id, remark)"
        " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 'APPROVED', ?, ?, ?, ?, ?, ?, ?, ?, ?);");
    bind_header_base(header, id, doc_no, doc_type, input.target_warehouse_id, warehouse_id,
                     validated, archive_partner_id, customer_id);
    header.bind(13, order_status)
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

  Stmt header(
      conn,
      "INSERT INTO doc_header (id, doc_no, doc_type, doc_date, warehouse_id,"
      " target_warehouse_id, partner_id, customer_id, customer, biz_category,"
      " salesperson_id, salesperson_name,"
      " status, order_status, total_qty, total_amount_cents, created_at, created_by,"
      " approved_at, approved_by, request_id, remark)"
      " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 'DRAFT', ?, ?, ?, ?, ?, NULL, NULL, ?, ?);");
  bind_header_base(header, id, doc_no, doc_type, input.target_warehouse_id, warehouse_id, validated,
                   archive_partner_id, customer_id);
  header.bind(13, order_status)
      .bind(14, validated.total_qty)
      .bind(15, validated.total_amount)
      .bind(16, stamp.at)
      .bind(17, stamp.by)
      .bind(18, input.request_id)
      .bind(19, input.remark)
      .run();
}

std::vector<std::int64_t> insert_lines(Conn& conn, std::int64_t doc_id,
                                       std::vector<DocLineInput>& lines, bool cost_adjust) {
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
      rate_bp = line.tax_rate_bp >= 0 ? line.tax_rate_bp
                                      : archive_store::item_default_tax_rate(conn, line.item_id);
      compute_line_tax(amount, rate_bp, line.price_includes_tax, net_cents, tax_cents);
      // 回写解析后的税额，审核时按口径取净额无需再查一次默认税率。
      line.tax_rate_bp = rate_bp;
      line.net_cents = net_cents;
      line.tax_cents = tax_cents;
    }
    Stmt insert_line(conn, "INSERT INTO doc_line (id, doc_id, line_no, item_id, qty, price_cents,"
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

void bump_header_version(Conn& conn, std::int64_t doc_id) {
  // 新建即审核：版本从 0 走到 1，与「审核成功 version+1」保持一致。
  Stmt bump(conn, "UPDATE doc_header SET version = 1 WHERE id = ?;");
  bump.bind(1, doc_id).run();
}

} // namespace xiaotu::document_internal::document_writer
