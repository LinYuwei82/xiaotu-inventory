#include "core_stage.h"

namespace xiaotu::test_core {

void stage_fund_balances_aging_part_1(MainFixture& f, SharedState& state);
void stage_fund_balances_aging_part_2(MainFixture& f, SharedState& state);
void stage_fund_balances_aging_part_3(MainFixture& f, SharedState& state);

void stage_fund_balances_aging_part_1(MainFixture& f, SharedState& state) {
      auto& db = f.db;
      auto& items = f.items;
      auto& warehouses = f.warehouses;
      auto& suppliers = f.suppliers;
      auto& customers = f.customers;
      auto& units = f.units;
      auto& documents = f.documents;
      auto& stock = f.stock;
      auto& finance = f.finance;
      auto& settlements = f.settlements;
      auto& reports = f.reports;
      auto& warehouse_list = f.warehouse_list;
      auto& sales_item = state.sales_item;
      const auto& customer_key = state.customer_key;
      // 预收：不填分摊也应保存，资金流水与余额要跟着变动。
      const auto prepayment = f.make_settlement(1, customer_key, 500, {}, "预收");
      check(prepayment.settle_no.rfind("SK", 0) == 0, "预收也应使用收款单号");
      const auto fund_ledger = settlements.ledger(1, kMonthStart, kToday);
      check(!fund_ledger.empty() && fund_ledger.front().opening, "资金流水应包含期初行");
      check(fund_ledger.back().balance_cents == 4000, "资金流水期末余额应为 40.00 元");

      const auto fund_balances = settlements.account_balances(kToday);
      check(fund_balances.size() == 1 && fund_balances.front().inflow_cents == 4000 &&
                fund_balances.front().outflow_cents == 0 &&
                fund_balances.front().balance_cents == 4000,
            "账户余额应为累计收款减累计付款");

      settlements.reverse(prepayment.id);
      check(settlements.ledger(1, kMonthStart, kToday).back().balance_cents == 3500,
            "撤销预收后资金余额应回退");

      // 资金余额符号：期初 + 收款 − 付款，支出列不重复负号。
      const auto payment = f.make_settlement(-1, customer_key, 500, {}, "付款");
      const auto after_payment = settlements.account_balances(kToday);
      check(after_payment.size() == 1 && after_payment.front().outflow_cents == 500 &&
                after_payment.front().balance_cents == 3000,
            "期初 3500 付款 500 后余额应为 3000（不是 4000）");
      const auto payment_row = settlements.ledger(1, kMonthStart, kToday).back();
      check(payment_row.expense_cents == 500 && payment_row.balance_cents == 3000,
            "资金流水支出列应显示正数 500，余额 3000");
      settlements.reverse(payment.id);
}

void stage_fund_balances_aging_part_2(MainFixture& f, SharedState& state) {
      auto& db = f.db;
      auto& items = f.items;
      auto& warehouses = f.warehouses;
      auto& suppliers = f.suppliers;
      auto& customers = f.customers;
      auto& units = f.units;
      auto& documents = f.documents;
      auto& stock = f.stock;
      auto& finance = f.finance;
      auto& settlements = f.settlements;
      auto& reports = f.reports;
      auto& warehouse_list = f.warehouse_list;
      auto& sales_item = state.sales_item;
      const auto& customer_key = state.customer_key;
      const auto after_payment_reverse = settlements.account_balances(kToday);
      check(after_payment_reverse.front().balance_cents == 3500,
            "撤销付款后余额应回到 3500");
      const auto reversed_payment_row = settlements.ledger(1, kMonthStart, kToday).back();
      check(reversed_payment_row.expense_cents == 500 &&
                reversed_payment_row.balance_cents == 3500,
            "撤销付款的支出列不应出现负号，余额回到 3500");

      // 账龄按截止日时点还原：业务日期晚于截止日不计入，核销按核销日期还原。
      // 每月 1 日跑测试时月初与今天相同，跳过该场景避免日期重合。
}

void stage_fund_balances_aging_part_3(MainFixture& f, SharedState& state) {
      auto& db = f.db;
      auto& items = f.items;
      auto& warehouses = f.warehouses;
      auto& suppliers = f.suppliers;
      auto& customers = f.customers;
      auto& units = f.units;
      auto& documents = f.documents;
      auto& stock = f.stock;
      auto& finance = f.finance;
      auto& settlements = f.settlements;
      auto& reports = f.reports;
      auto& warehouse_list = f.warehouse_list;
      auto& sales_item = state.sales_item;
      const auto& customer_key = state.customer_key;
      if (kMonthStart != kToday) {
        const auto point_customer = customers.create(
            xiaotu::gen::CustomerRow{.code = "KH900", .name = "时点客户"});
        const std::string point_key = "P:" + std::to_string(point_customer.id);
        xiaotu::DocInput month_sale;
        month_sale.doc_type = "SAL_OUT";
        month_sale.warehouse_id = warehouse_list.at(0).id;
        month_sale.doc_date = kMonthStart;
        month_sale.partner_id = point_customer.id;
        month_sale.lines.push_back(
            xiaotu::DocLineInput{.item_id = sales_item.id, .qty = q(1), .price_cents = 1000});
        const auto month_doc = documents.save_and_approve(month_sale);
        xiaotu::DocInput today_sale = month_sale;
        today_sale.doc_date = kToday;
        documents.save_and_approve(today_sale);

        // 截止到月初：只看到月初那张，且未被今天才发生的核销冲减。
        std::int64_t before_settle = -1;
        for (const auto& row : reports.finance.ar_ap_aging(1, kMonthStart)) {
          if (row.partner_key == point_key) before_settle = row.total_cents;
        }
        check(before_settle == 1000, "截止到月初只应包含月初单据 1000 分，今天单据不计入");

        std::int64_t month_entry_id = 0;
        for (const auto& row : finance.entries(1, point_key)) {
          if (row.doc_id == month_doc.id) month_entry_id = row.id;
        }
        xiaotu::SettlementCreateInput point_settle;
        point_settle.direction = 1;
        point_settle.partner_key = point_key;
        point_settle.amount_cents = 1000;
        point_settle.account_id = 1;
        point_settle.method = "CASH";
        point_settle.settled_on = kToday;
        point_settle.allocations.push_back(
            xiaotu::AllocationInput{.entry_id = month_entry_id, .amount_cents = 1000});
        settlements.create(point_settle);

        std::int64_t after_at_month = -1;
        std::int64_t after_at_today = -1;
        for (const auto& row : reports.finance.ar_ap_aging(1, kMonthStart)) {
          if (row.partner_key == point_key) after_at_month = row.total_cents;
        }
        for (const auto& row : reports.finance.ar_ap_aging(1, kToday)) {
          if (row.partner_key == point_key) after_at_today = row.total_cents;
        }
        check(after_at_month == 1000, "截止到月初时，今天的核销不应提前冲减月初余额");
        check(after_at_today == 1000,
              "截止到今天时，月初单据已核销、只剩今天单据 1000 分");
        customers.remove(point_customer.id);
      }
}

void stage_fund_balances_aging(MainFixture& f, SharedState& state) {
  stage_fund_balances_aging_part_1(f, state);
  stage_fund_balances_aging_part_2(f, state);
  stage_fund_balances_aging_part_3(f, state);
}

}  // namespace xiaotu::test_core
