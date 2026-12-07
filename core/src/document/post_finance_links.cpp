// 审核/反审核的往来台账与订单转换数量副作用。

#include "post_internal.h"

#include "ar_ap_store.h"
#include "order_store.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "xiaotu/error.h"

namespace xiaotu::document_internal {

// 审核时生成往来台账：销售应收、采购应付，退货为负数（红字）。
void create_ar_ap_entry(Conn& conn, const DocumentDefinition& definition, const DocInput& input,
                        const ValidatedDoc& validated, std::int64_t doc_id,
                        const std::string& doc_no) {
  if (definition.finance_direction == 0) {
    return;
  }
  ar_ap_store::insert_ar_ap_entry(conn, definition, input, validated, doc_id, doc_no);
}

// 反审核：已核销必须拦截；未核销则作废台账，不物理删除。
void void_ar_ap_entry(Conn& conn, std::int64_t doc_id) {
  std::int64_t entry_id = 0;
  std::int64_t settled = 0;
  if (!ar_ap_store::find_open_ar_ap_entry(conn, doc_id, entry_id, settled)) {
    return;
  }
  if (settled != 0) {
    throw AppError("ENTRY_SETTLED", "该单据已有核销记录，请先撤销核销再反审核");
  }
  ar_ap_store::mark_ar_ap_voided(conn, entry_id);
}

// 反审核销售出库单时，把来源订单行的已转数量退回去；订单状态按剩余量重算。
void release_order_conversions(Conn& conn, std::int64_t doc_id) {
  const std::vector<OrderLineLink> links = order_store::load_order_links(conn, doc_id);
  std::vector<std::int64_t> order_ids;
  for (const OrderLineLink& link : links) {
    order_store::decrease_converted_qty(conn, link.order_line_id, link.qty);
    std::int64_t order_id = 0;
    if (order_store::line_owner_doc_id(conn, link.order_line_id, order_id)) {
      if (std::find(order_ids.begin(), order_ids.end(), order_id) == order_ids.end()) {
        order_ids.push_back(order_id);
      }
    }
  }
  for (const std::int64_t order_id : order_ids) {
    std::string order_status;
    if (!order_store::find_order_status(conn, order_id, order_status))
      continue;
    // 已关闭的订单保持关闭，只允许释放数量，不自动恢复可转状态。
    if (order_status == "CLOSED")
      continue;
    const std::int64_t remaining = order_store::count_unconverted_lines(conn, order_id);
    order_store::update_order_status(conn, order_id, remaining == 0 ? "CONVERTED" : "CONFIRMED");
  }
}

} // namespace xiaotu::document_internal
