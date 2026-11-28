#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/settlement_service.h"

namespace xiaotu {

// 往来记录（ar_ap_entry）中核销需要的最小字段。
struct ArApEntryState {
  std::int64_t id = 0;
  std::int64_t amount = 0;
  std::int64_t settled = 0;
  std::string partner_key;
  std::string partner_name;
  int direction = 0;
  std::string status;
};

// 资金流水行 + 带符号金额：余额累计需要原始符号（撤销行为负数），
// 展示用的收入/支出列只放绝对值。
struct LedgerEntry {
  FundLedgerRow row;
  std::int64_t signed_amount = 0;
};

// 收付款仓储：本模块所有 SQL 的唯一出口。全部为无状态静态方法，
// 调用方必须传入当前事务的 Conn。业务校验与错误文案留在服务层。
struct SettlementRepository {
  // --- 资金账户 ---
  static bool account_active(Conn& conn, std::int64_t account_id);
  static std::optional<std::int64_t> account_opening(Conn& conn, std::int64_t account_id);
  static std::int64_t all_accounts_opening(Conn& conn);

  // --- 往来单位 ---
  static std::string partner_name(Conn& conn, std::string_view partner_key);

  // --- 往来记录核销 ---
  static std::optional<ArApEntryState> load_entry(Conn& conn, std::int64_t entry_id);
  static void apply_allocation(Conn& conn, std::int64_t entry_id, std::int64_t amount);

  // --- 收付款单 ---
  static std::string last_settle_no(Conn& conn, std::string_view prefix);
  static void insert(Conn& conn, const SettlementRow& row, std::string_view created_at,
                     std::string_view created_by);
  static std::optional<SettlementRow> load(Conn& conn, std::int64_t settlement_id);
  static bool has_reversal(Conn& conn, std::int64_t settlement_id);
  static void insert_allocation(Conn& conn, std::int64_t settlement_id,
                                std::int64_t entry_id, std::int64_t amount,
                                std::string_view created_at);
  static std::vector<AllocationInput> allocations_of(Conn& conn,
                                                     std::int64_t settlement_id);
  static std::vector<SettlementRow> list(Conn& conn, int direction,
                                         const std::vector<std::string>& partner_keys);

  // --- 资金流水与余额 ---
  static std::int64_t prior_sum(Conn& conn, std::int64_t account_id,
                                std::string_view start);
  static std::vector<LedgerEntry> ledger_rows(Conn& conn, std::int64_t account_id,
                                              std::string_view start,
                                              std::string_view end);
  static std::vector<FundBalanceRow> account_balances(Conn& conn, std::string_view cut);
};

}  // namespace xiaotu
