#include "xiaotu/settlement_service.h"

#include "xiaotu/db.h"

#include <algorithm>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "settlement_internal.h"
#include "xiaotu/audit.h"
#include "xiaotu/context.h"
#include "xiaotu/error.h"
#include "xiaotu/ids.h"
#include "xiaotu/partner_resolve.h"

namespace xiaotu {
namespace {

std::string next_settle_no(Conn& conn, const std::string& date, int direction) {
  std::string compact = date;
  compact.erase(std::remove(compact.begin(), compact.end(), '-'), compact.end());
  // 收款 SK、付款 FK；老单号 HX 原样保留，互不影响。
  const std::string prefix = std::string(direction == 1 ? "SK" : "FK") + compact + "-";
  const std::string last = SettlementRepository::last_settle_no(conn, prefix);
  int sequence = 1;
  if (!last.empty()) {
    const std::size_t dash = last.rfind('-');
    if (dash != std::string::npos) {
      // 脏单号（后缀非数字或溢出）不能让 std::stoi 抛异常变成 500，回落从 1 重新计数。
      const std::string suffix = last.substr(dash + 1);
      bool digits = !suffix.empty() && suffix.size() <= 9;
      for (char c : suffix) {
        if (c < '0' || c > '9') {
          digits = false;
          break;
        }
      }
      if (digits) {
        sequence = std::stoi(suffix) + 1;
      }
    }
  }
  std::string number = std::to_string(sequence);
  while (number.size() < 4) {
    number.insert(number.begin(), '0');
  }
  return prefix + number;
}

bool valid_method(const std::string& method) {
  return method == "CASH" || method == "BANK" || method == "WECHAT" ||
         method == "ALIPAY" || method == "OTHER";
}

void ensure_account(Conn& conn, std::int64_t account_id) {
  if (account_id <= 0) {
    throw AppError("INVALID_INPUT", "请选择资金账户");
  }
  if (!FundRepository::account_active(conn, account_id)) {
    throw AppError("INVALID_INPUT", "资金账户不存在或已停用");
  }
}

void validate_input(const SettlementCreateInput& input) {
  if (input.direction != 1 && input.direction != -1) {
    throw AppError("INVALID_INPUT", "收付款方向无效");
  }
  if (input.amount_cents <= 0) {
    throw AppError("INVALID_INPUT", "收付款金额必须大于 0");
  }
  if (!valid_method(input.method)) {
    throw AppError("INVALID_INPUT", "结算方式无效");
  }
  std::int64_t allocated = 0;
  for (const auto& item : input.allocations) {
    allocated += item.amount_cents;
  }
  if (allocated > input.amount_cents) {
    throw AppError("INVALID_INPUT", "分摊合计不能超过收付款金额");
  }
}

void ensure_allocatable(const ArApEntryState& entry, std::int64_t amount_cents) {
  const std::int64_t outstanding = entry.amount - entry.settled;
  const bool same_sign = (outstanding > 0 && amount_cents > 0) ||
                         (outstanding < 0 && amount_cents < 0);
  if (!same_sign) {
    throw AppError("SETTLE_DIRECTION", "核销金额方向与未核销余额不一致");
  }
  const std::int64_t abs_outstanding = outstanding < 0 ? -outstanding : outstanding;
  const std::int64_t abs_amount = amount_cents < 0 ? -amount_cents : amount_cents;
  if (abs_amount > abs_outstanding) {
    throw AppError("SETTLE_OVER", "核销金额超过未核销余额");
  }
}

ArApEntryState load_allocated_entry(Conn& conn, const AllocationInput& item, int direction) {
  if (item.entry_id == 0 || item.amount_cents == 0) {
    throw AppError("INVALID_INPUT", "核销分摊不能为空");
  }
  const std::optional<ArApEntryState> loaded =
      ArApEntryRepository::load_entry(conn, item.entry_id);
  if (!loaded.has_value()) {
    throw AppError("NOT_FOUND", "往来记录不存在");
  }
  const ArApEntryState& entry = *loaded;
  if (entry.status == "VOIDED") {
    throw AppError("ENTRY_VOIDED", "往来记录已作废，不能核销");
  }
  if (entry.direction != direction) {
    throw AppError("INVALID_INPUT", "只能核销同一方向的单据");
  }
  ensure_allocatable(entry, item.amount_cents);
  return entry;
}

std::vector<ArApEntryState> load_entries(Conn& conn, const SettlementCreateInput& input) {
  std::vector<ArApEntryState> entries;
  std::set<std::int64_t> seen;
  for (const auto& item : input.allocations) {
    if (!seen.insert(item.entry_id).second) {
      throw AppError("INVALID_INPUT", "同一张单据不能重复分摊");
    }
    entries.push_back(load_allocated_entry(conn, item, input.direction));
  }
  return entries;
}

void resolve_partner(Conn& conn, const SettlementCreateInput& input,
                     const std::vector<ArApEntryState>& entries, std::string& partner_key,
                     std::string& partner_name) {
  partner_key = input.partner_key;
  partner_name = input.partner_name;
  if (!entries.empty()) {
    if (partner_key.empty()) {
      partner_key = entries.front().partner_key;
    }
    // 历史 C:/S: 与新 P: 可能同时存在，按 partner 维度判断是否同一单位。
    const std::string dimension = partner_dimension_key(conn, partner_key);
    for (const auto& entry : entries) {
      if (partner_dimension_key(conn, entry.partner_key) != dimension) {
        throw AppError("INVALID_INPUT", "只能核销同一往来单位、同一方向的单据");
      }
    }
    if (partner_name.empty()) {
      partner_name = entries.front().partner_name;
    }
  }
  if (partner_key.empty()) {
    throw AppError("INVALID_INPUT", "请选择往来单位");
  }
  if (partner_name.empty()) {
    partner_name = ArApEntryRepository::partner_name(conn, partner_key);
  }
  if (partner_name.empty()) {
    throw AppError("NOT_FOUND", "往来单位不存在");
  }
}

SettlementRow build_settlement(const SettlementCreateInput& input, const std::string& partner_key,
                               const std::string& partner_name, const std::string& date,
                               const std::string& settle_no) {
  SettlementRow created;
  created.id = next_id();
  created.settle_no = settle_no;
  created.direction = input.direction;
  created.partner_key = partner_key;
  created.partner_name = partner_name;
  created.amount_cents = input.amount_cents;
  created.settled_on = date;
  created.note = input.note;
  created.account_id = input.account_id;
  created.method = input.method;
  created.operator_name = input.operator_name.empty() ? current_user() : input.operator_name;
  return created;
}

void persist_settlement(Conn& conn, const SettlementCreateInput& input,
                        const SettlementRow& created) {
  SettlementRepository::insert(conn, created, now_text(), current_user());
  for (const auto& item : input.allocations) {
    SettlementRepository::insert_allocation(conn, created.id, item.entry_id, item.amount_cents,
                                            now_text());
    ArApEntryRepository::apply_allocation(conn, item.entry_id, item.amount_cents);
  }
  audit_write(conn, "create", "settlement", created.id, created.settle_no,
              "{\"direction\":" + std::to_string(created.direction) +
                  ",\"amount_cents\":" + std::to_string(created.amount_cents) +
                  ",\"account_id\":" + std::to_string(created.account_id) + "}");
}

}  // namespace

SettlementRow SettlementService::create(const SettlementCreateInput& input) {
  validate_input(input);
  SettlementRow created;
  db_.write_durable([&](Conn& conn) {
    ensure_account(conn, input.account_id);
    const std::vector<ArApEntryState> entries = load_entries(conn, input);
    std::string partner_key;
    std::string partner_name;
    resolve_partner(conn, input, entries, partner_key, partner_name);
    const std::string date =
        input.settled_on.empty() ? now_text().substr(0, 10) : input.settled_on;
    created = build_settlement(input, partner_key, partner_name, date,
                               next_settle_no(conn, date, input.direction));
    persist_settlement(conn, input, created);
  });
  return created;
}

SettlementRow SettlementService::reverse(std::int64_t settlement_id) {
  SettlementRow created;
  db_.write_durable([&](Conn& conn) {
    const std::optional<SettlementRow> loaded =
        SettlementRepository::load(conn, settlement_id);
    if (!loaded.has_value()) {
      throw AppError("NOT_FOUND", "收付款记录不存在");
    }
    const SettlementRow& original = *loaded;
    if (original.reverses_id != 0 || original.amount_cents < 0) {
      throw AppError("INVALID_STATUS", "撤销记录不能再次撤销");
    }
    if (SettlementRepository::has_reversal(conn, settlement_id)) {
      throw AppError("INVALID_STATUS", "该收付款记录已撤销");
    }

    const std::vector<AllocationInput> allocations =
        SettlementRepository::allocations_of(conn, settlement_id);

    const std::string date = now_text().substr(0, 10);
    created.id = next_id();
    created.settle_no = next_settle_no(conn, date, original.direction);
    created.direction = original.direction;
    created.partner_key = original.partner_key;
    created.partner_name = original.partner_name;
    created.amount_cents = -original.amount_cents;
    created.settled_on = date;
    created.reverses_id = settlement_id;
    created.note = "撤销 " + original.settle_no;
    created.account_id = original.account_id;
    created.method = original.method;
    created.operator_name = original.operator_name.empty() ? current_user()
                                                           : original.operator_name;

    SettlementRepository::insert(conn, created, now_text(), current_user());

    for (const auto& item : allocations) {
      SettlementRepository::insert_allocation(conn, created.id, item.entry_id,
                                              item.amount_cents, now_text());
      ArApEntryRepository::apply_allocation(conn, item.entry_id, item.amount_cents);
    }
    audit_write(conn, "reverse", "settlement", created.id, created.settle_no,
                "{\"reverses\":\"" + original.settle_no + "\"}");
  });
  return created;
}

std::vector<SettlementRow> SettlementService::list(int direction,
                                                   std::string_view partner_key) const {
  std::vector<SettlementRow> rows;
  db_.read([&](Conn& conn) {
    // 按单位筛选时展开历史键：C:/S: 与新 P: 属于同一 partner 维度。
    const std::vector<std::string> aliases =
        partner_key.empty() ? std::vector<std::string>{}
                            : partner_key_aliases(conn, partner_key);
    rows = SettlementRepository::list(conn, direction, aliases);
  });
  return rows;
}

std::vector<FundLedgerRow> SettlementService::ledger(std::int64_t account_id,
                                                     std::string_view from,
                                                     std::string_view to) const {
  std::vector<FundLedgerRow> rows;
  db_.read([&](Conn& conn) {
    // account_id > 0：指定账户；0：历史「未指定账户」；-1：全部账户（含未指定）。
    const bool all_accounts = account_id < 0;
    std::int64_t opening = 0;
    if (all_accounts) {
      opening = FundRepository::all_accounts_opening(conn);
    } else if (account_id > 0) {
      const std::optional<std::int64_t> account_opening =
          FundRepository::account_opening(conn, account_id);
      if (!account_opening.has_value()) {
        throw AppError("NOT_FOUND", "资金账户不存在");
      }
      opening = *account_opening;
    }

    const std::string start = from.empty() ? std::string("0000-01-01") : std::string(from);
    const std::string end = to.empty() ? std::string("9999-12-31") : std::string(to);

    opening += FundRepository::prior_sum(conn, account_id, start);

    std::int64_t balance = opening;
    rows.push_back(FundLedgerRow{.opening = true,
                                 .settled_on = start == "0000-01-01" ? std::string{}
                                                                     : start,
                                 .note = "期初余额",
                                 .balance_cents = balance});

    for (LedgerEntry& entry : FundRepository::ledger_rows(conn, account_id, start, end)) {
      // 余额仍按带符号金额累计，保证撤销后余额回退。
      balance += entry.signed_amount;
      entry.row.balance_cents = balance;
      rows.push_back(std::move(entry.row));
    }
  });
  return rows;
}

std::vector<FundBalanceRow> SettlementService::account_balances(
    std::string_view as_of) const {
  std::vector<FundBalanceRow> rows;
  db_.read([&](Conn& conn) {
    const std::string cut = as_of.empty() ? std::string("9999-12-31") : std::string(as_of);
    rows = FundRepository::account_balances(conn, cut);
  });
  return rows;
}

}  // namespace xiaotu
