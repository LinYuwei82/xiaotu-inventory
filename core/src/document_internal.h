#pragma once

// 单据模块内部共享：document.cpp 与拆分出的 persist / validate / post 三个实现文件
// 之间的结构体与函数声明。仅供 core/src 内部使用，不对外暴露。

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/document.h"
#include "xiaotu/models.h"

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

// 单据仓储：所有单据相关 SQL 的唯一出口。全部为无状态静态方法，
// 调用方必须传入当前事务的 Conn。
struct DocumentRepository {
  // --- 计数与系统参数 ---
  static std::int64_t document_count(Conn& conn);
  static bool cost_basis_is_net(Conn& conn);
  static bool allow_negative_stock(Conn& conn);

  // --- 档案与名称查询 ---
  static bool warehouse_active(Conn& conn, std::int64_t warehouse_id);
  static void item_code_name(Conn& conn, std::int64_t item_id, std::string& code,
                             std::string& name);
  static bool employee_name(Conn& conn, std::int64_t employee_id, std::string& name);
  static bool archive_name(Conn& conn, bool customer, std::int64_t archive_id,
                           std::string& name);
  static bool item_active(Conn& conn, std::int64_t item_id);
  static bool item_unit_decimals(Conn& conn, std::int64_t item_id, std::string& unit,
                                 int& decimals);
  static std::int64_t item_default_tax_rate(Conn& conn, std::int64_t item_id);

  // --- 信用额度 ---
  static std::int64_t credit_limit_for_partner(Conn& conn, std::int64_t partner_id,
                                               bool& found);
  static std::int64_t credit_limit_for_customer(Conn& conn, std::int64_t customer_id,
                                                bool& found);
  static std::int64_t merged_open_ar_ap_cents(Conn& conn, std::int64_t seed_partner_id);

  // --- 库存结存与流水 ---
  static BalanceState read_balance(Conn& conn, std::int64_t warehouse_id,
                                   std::int64_t item_id);
  static void apply_balance_delta(Conn& conn, std::int64_t warehouse_id,
                                  std::int64_t item_id, std::int64_t delta_qty,
                                  std::int64_t delta_amount);
  static void write_move(Conn& conn, const std::string& biz_type, std::int64_t doc_id,
                         std::int64_t line_id, std::int64_t warehouse_id,
                         std::int64_t item_id, const std::string& biz_time,
                         std::int64_t delta_qty, std::int64_t delta_amount);
  static void ensure_available(Conn& conn, std::int64_t warehouse_id, std::int64_t item_id,
                               std::int64_t need);

  // --- 单据头/明细写入 ---
  static bool find_doc_by_request(Conn& conn, const std::string& request_id,
                                  std::int64_t& id, std::string& doc_no,
                                  std::int64_t& version);
  static void insert_header(Conn& conn, std::int64_t id, const std::string& doc_no,
                            std::string_view doc_type, PartnerKind partner_kind,
                            const DocInput& input, std::int64_t warehouse_id,
                            const ValidatedDoc& validated, bool approved,
                            std::string_view order_status);
  static std::vector<std::int64_t> insert_lines(Conn& conn, std::int64_t doc_id,
                                                std::vector<DocLineInput>& lines,
                                                bool cost_adjust);
  static void bump_header_version(Conn& conn, std::int64_t doc_id);

  // --- 往来台账 ---
  static void insert_ar_ap_entry(Conn& conn, const DocumentDefinition& definition,
                                 const DocInput& input, const ValidatedDoc& validated,
                                 std::int64_t doc_id, const std::string& doc_no);
  static bool find_open_ar_ap_entry(Conn& conn, std::int64_t doc_id,
                                    std::int64_t& entry_id, std::int64_t& settled);
  static void mark_ar_ap_voided(Conn& conn, std::int64_t entry_id);

  // --- 订单转换 ---
  static std::vector<OrderLineLink> load_order_links(Conn& conn, std::int64_t doc_id);
  static void decrease_converted_qty(Conn& conn, std::int64_t order_line_id,
                                     std::int64_t qty);
  static bool line_owner_doc_id(Conn& conn, std::int64_t line_id, std::int64_t& doc_id);
  static bool find_order_status(Conn& conn, std::int64_t doc_id, std::string& status);
  static std::int64_t count_unconverted_lines(Conn& conn, std::int64_t order_id);
  static void update_order_status(Conn& conn, std::int64_t order_id,
                                  std::string_view status);

  // --- 草稿读写 ---
  static void read_draft_header(Conn& conn, std::int64_t doc_id, DocHeaderState& state);
  static void read_delete_draft_header(Conn& conn, std::int64_t doc_id,
                                       DocHeaderState& state);
  static void update_draft_header(Conn& conn, std::int64_t doc_id, const DocInput& input,
                                  const ValidatedDoc& validated, PartnerKind partner_kind);
  static void delete_doc_lines(Conn& conn, std::int64_t doc_id);
  static void delete_header_guarded(Conn& conn, std::int64_t doc_id,
                                    std::int64_t expected_version);
  static void delete_header(Conn& conn, std::int64_t doc_id);

  // --- 审核与反审核 ---
  static void read_approve_header(Conn& conn, std::int64_t doc_id, DocHeaderState& state);
  static std::vector<std::int64_t> load_lines_for_approve(Conn& conn, std::int64_t doc_id,
                                                          std::vector<DocLineInput>& lines);
  static void approve_header(Conn& conn, std::int64_t doc_id, const ValidatedDoc& validated,
                             std::string_view approved_at, std::string_view approved_by,
                             std::int64_t expected_version);
  static void confirm_order(Conn& conn, std::int64_t doc_id);
  static void close_order_status(Conn& conn, std::int64_t doc_id);
  static void read_reverse_header(Conn& conn, std::int64_t doc_id, DocHeaderState& state);
  static std::vector<LedgerRow> load_ledger_rows(Conn& conn, std::int64_t doc_id,
                                                 const std::string& doc_type);
  static void insert_reverse_ledger(Conn& conn, std::int64_t doc_id, const LedgerRow& row,
                                    const std::string& biz_type);
  static void void_header(Conn& conn, std::int64_t doc_id, std::int64_t expected_version);

  // --- 详情 / 列表 ---
  static void load_detail_header(Conn& conn, std::int64_t doc_id, DocDetail& detail);
  static void load_detail_lines(Conn& conn, std::int64_t doc_id,
                                std::vector<DocLineInput>& lines);
  static std::vector<DocSummary> load_doc_summaries(Conn& conn, std::string_view doc_type,
                                                    int limit);
  static void load_doc_page(Conn& conn, const DocListQuery& query, int page_size,
                            std::int64_t offset, DocListPage& result);

  // --- 订单下推 / 关闭 ---
  static void read_order_header(Conn& conn, std::int64_t order_id, OrderHeaderState& state);
  static std::vector<OrderLineRow> load_order_lines(Conn& conn, std::int64_t order_id);
  static void increment_converted_qty(Conn& conn, std::int64_t order_line_id,
                                      std::int64_t qty);
  static void read_close_order_header(Conn& conn, std::int64_t order_id,
                                      OrderHeaderState& state);
};

// --- 校验（document_validate.cpp） ---
void enforce_document_quota(Conn& conn);
CostBasis current_cost_basis(Conn& conn);
ValidatedDoc validate_document(Conn& conn, const DocInput& input,
                               const DocumentDefinition& definition, bool require_lines,
                               bool ensure_partner);
void enforce_credit_limit(Conn& conn, const DocumentDefinition& definition,
                          const DocInput& input, const ValidatedDoc& validated,
                          std::int64_t doc_id, bool confirm_credit, const std::string& mode);
void ensure_doc_version(std::int64_t doc_id, std::int64_t current, std::int64_t expected,
                        std::string_view action);
void ensure_warehouse(Conn& conn, std::int64_t warehouse_id);
std::string doc_detail(const std::string& doc_type, const ValidatedDoc& validated);

// --- 纯函数（document.cpp 定义，供过账流程调用） ---
std::int64_t header_warehouse_id(const DocumentDefinition& definition, const DocInput& input);

}  // namespace xiaotu::document_internal
