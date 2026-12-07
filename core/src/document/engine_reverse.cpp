// 反审核：先完成核销、后续成本与库存占用检查，再按原流水写红字回冲。

#include "post_internal.h"

#include "archive_store.h"
#include "inventory_store.h"
#include "reverse_store.h"

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "xiaotu/audit.h"
#include "xiaotu/db.h"
#include "xiaotu/error.h"
#include "xiaotu/qty.h"

namespace xiaotu {
namespace {

using document_internal::LedgerRow;
using BalanceKey = std::pair<std::int64_t, std::int64_t>;

void ensure_cost_adjust_reversible(Conn& conn, const std::vector<LedgerRow>& rows) {
  // 反审核会把调整金额反向扣除；若后续业务已把这份金额结转出去，
  // 直接回退会让结存金额变负，必须拒绝并提示先处理后续业务。
  std::map<BalanceKey, std::int64_t> required;
  for (const LedgerRow& row : rows) {
    if (row.amount > 0) {
      required[{row.warehouse_id, row.item_id}] += row.amount;
    }
  }
  for (const auto& [key, amount] : required) {
    const document_internal::BalanceState balance =
        document_internal::inventory_store::read_balance(conn, key.first, key.second);
    if (balance.amount - amount < 0) {
      throw AppError("REVERSE_WOULD_NEGATIVE",
                     "反审核会使结存金额为负，请先处理后续出库或成本调整");
    }
  }
}

void ensure_inbound_reversible(Conn& conn, const std::vector<LedgerRow>& rows) {
  // 入库类单据（采购入库、销售退货、其他入库、调拨入库腿、盘盈）反审核会扣回库存。
  // 如果这批货已被后续出库消耗，直接回退会把结存扣成负数，必须在写流水前拒绝。
  std::map<BalanceKey, std::int64_t> inbound;
  for (const LedgerRow& row : rows) {
    if (row.qty > 0)
      inbound[{row.warehouse_id, row.item_id}] += row.qty;
  }
  for (const auto& [key, qty] : inbound) {
    const document_internal::BalanceState balance =
        document_internal::inventory_store::read_balance(conn, key.first, key.second);
    if (balance.qty - qty >= 0)
      continue;
    std::string code;
    std::string name;
    document_internal::archive_store::item_code_name(conn, key.second, code, name);
    throw AppError("REVERSE_WOULD_NEGATIVE",
                   "反审核会使结存数量为负：" + code + " " + name + " 当前结存 " +
                       qty_text(balance.qty) + "，需撤回 " + qty_text(qty) + "；请先处理后续出库");
  }
}

void insert_reverse_moves(Conn& conn, std::int64_t doc_id, const std::string& doc_type,
                          const std::vector<document_internal::LedgerRow>& rows) {
  for (const document_internal::LedgerRow& row : rows) {
    // 单腿单据沿用 REVERSE；调拨的入库腿追加独立类型，避免同一明细行的唯一索引冲突。
    const std::string reverse_type =
        row.biz_type == doc_type ? "REVERSE" : row.biz_type + "_REVERSE";
    document_internal::reverse_store::insert_reverse_ledger(conn, doc_id, row, reverse_type);
    document_internal::inventory_store::apply_balance_delta(conn, row.warehouse_id, row.item_id,
                                                            -row.qty, -row.amount);
  }
}

} // namespace

void DocumentEngine::reverse(std::int64_t doc_id, std::int64_t expected_version) {
  using namespace document_internal;
  db_.write_durable([&](Conn& conn) {
    DocHeaderState header;
    reverse_store::read_reverse_header(conn, doc_id, header);
    const std::string& doc_type = header.doc_type;
    ensure_doc_version(doc_id, header.version, expected_version, "reverse");
    if (header.status != "APPROVED") {
      throw AppError("INVALID_STATUS", "只有已审核的单据可以反审核");
    }
    const DocumentDefinition* reversed_definition = find_document_definition(doc_type);
    if (reversed_definition != nullptr && reversed_definition->role == DocumentRole::Order) {
      throw AppError("INVALID_STATUS", "订单不支持反审核，请使用关闭");
    }
    void_ar_ap_entry(conn, doc_id);

    const std::vector<LedgerRow> rows = reverse_store::load_ledger_rows(conn, doc_id, doc_type);

    if (doc_type == "CST_ADJ") {
      ensure_cost_adjust_reversible(conn, rows);
    }
    ensure_inbound_reversible(conn, rows);
    insert_reverse_moves(conn, doc_id, doc_type, rows);

    reverse_store::void_header(conn, doc_id, expected_version);
    release_order_conversions(conn, doc_id);

    if (const DocumentDefinition* definition = find_document_definition(doc_type)) {
      if (definition->on_reverse) {
        definition->on_reverse(conn, doc_id);
      }
    }
    audit_write(conn, "reverse", "document", doc_id, header.doc_no);
  });
}

} // namespace xiaotu
