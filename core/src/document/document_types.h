#pragma once

// 单据仓储共享的内部 DTO；不包含任何仓储聚合声明。

#include <cstdint>
#include <string>

namespace xiaotu::document_internal {

struct ValidatedDoc {
  std::string doc_date;
  std::string biz_time;
  std::string partner;
  std::string partner_key;
  std::string biz_category;
  std::int64_t salesperson_id = 0;
  std::string salesperson_name;
  std::int64_t total_qty = 0;
  std::int64_t total_amount = 0;
};

struct BalanceState {
  std::int64_t qty = 0;
  std::int64_t amount = 0;
};

struct LedgerRow {
  std::int64_t line_id;
  std::int64_t item_id;
  std::int64_t qty;
  std::int64_t amount;
  std::int64_t warehouse_id;
  std::string biz_type;
};

// 表头读取结果：各调用方只使用自己查询的列，未查询的字段保持默认值。
struct DocHeaderState {
  std::string doc_type;
  std::string status;
  std::string doc_no;
  std::string doc_date;
  std::string customer;
  std::string biz_category;
  std::string remark;
  std::int64_t warehouse_id = 0;
  std::int64_t target_warehouse_id = 0;
  std::int64_t partner_id = 0;
  std::int64_t customer_id = 0;
  std::int64_t salesperson_id = 0;
  std::int64_t version = 0;
};

// 订单表头读取结果：convert_order / close_order 共用。
struct OrderHeaderState {
  std::string doc_type;
  std::string status;
  std::string order_status;
  std::string doc_no;
  std::string customer;
  std::string remark;
  std::int64_t warehouse_id = 0;
  std::int64_t customer_id = 0;
  std::int64_t partner_id = 0;
  std::int64_t salesperson_id = 0;
};

// 出库行与来源订单行的关联（反审核回退已转数量用）。
struct OrderLineLink {
  std::int64_t order_line_id = 0;
  std::int64_t qty = 0;
};

// 订单行读取结果（下推时分配数量用）。
struct OrderLineRow {
  std::int64_t id = 0;
  std::int64_t item_id = 0;
  std::int64_t qty = 0;
  std::int64_t price_cents = 0;
  std::int64_t converted_qty = 0;
};

} // namespace xiaotu::document_internal
