#include "core_stage.h"

namespace xiaotu::test_core {

void stage_core_reports_part_3(MainFixture& f, SharedState& state, auto& statement);

auto stage_core_reports_part_1(MainFixture& f, SharedState& state) {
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
      auto& first_settlement = state.first_settlement;
      const auto& customer_key = state.customer_key;
      // 报表：流水明细、收发明细与账龄都从同一份流水/台账聚合，结果需自洽。
      xiaotu::ReportFilter report_filter;
      report_filter.from = kMonthStart;
      report_filter.to = kToday;
      report_filter.item_id = sales_item.id;
      const auto report_ledger = reports.stock.stock_ledger(report_filter);
      check(!report_ledger.empty() && report_ledger.size() == stock.ledger(sales_item.id).size(),
            "流水明细应与库存流水条数一致");
      check(report_ledger.front().biz_time.rfind(kToday, 0) == 0,
            "流水明细应按时间倒序取到当天记录");

      const auto flows = reports.stock.goods_flow(report_filter);
      check(flows.size() == 1 && flows.front().closing_qty == f.balance_of(sales_item.id).qty,
            "收发明细期末数应等于库存余额");
      check(flows.front().opening_qty == q(0), "11-01 起期初应为 0");

      const auto inv_summary = reports.stock.inventory_summary(report_filter);
      check(inv_summary.size() == 1 && inv_summary.front().item_id == sales_item.id,
            "进销存汇总应按商品返回一行");
      check(inv_summary.front().opening_qty == q(0) &&
                inv_summary.front().closing_qty == flows.front().closing_qty,
            "进销存汇总期末数量应等于收发明细期末");
      check(inv_summary.front().closing_amount_cents ==
                f.balance_of(sales_item.id).amount_cents,
            "进销存汇总期末金额应等于库存余额金额");

      // 销售毛利：收入取单据金额，成本取审核写入的库存流水；已反审核单据不计入。
      const auto profits = reports.sales.sales_profit(report_filter);
  return profits;
}

auto stage_core_reports_part_2(MainFixture& f, SharedState& state, auto& profits) {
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
      auto& first_settlement = state.first_settlement;
      const auto& customer_key = state.customer_key;
      check(profits.size() == 1 && profits.front().item_id == sales_item.id,
            "销售毛利应按商品返回一行");
      // 成本取审核写入的流水：退货按移动加权成本冲回 1000、
      // 两笔出库按均价 1000 结转 3000 + 2000；已反审核的销售单不计入。
      check(profits.front().qty == q(4) && profits.front().revenue_cents == 3000 &&
                profits.front().cost_cents == 4000 && profits.front().profit_cents == -1000,
            "销售毛利应为 4 件 / 收入 3000 / 成本 4000 / 毛利 -1000 分");

      const auto aging = reports.finance.ar_ap_aging(1, kToday);
      std::int64_t expected_ar = 0;
      for (const auto& row : finance.entries(1, customer_key)) {
        if (row.status != "VOIDED") expected_ar += row.outstanding_cents;
      }
      check(aging.size() == 1 && aging.front().total_cents == expected_ar,
            "账龄合计应等于未作废往来记录的未核销余额");
      check(aging.front().not_due_cents == expected_ar && aging.front().d90_plus_cents == 0,
            "截止日当天到期的记录应全部落在未到期桶");

      // 对账单：期初 + 单据 - 核销 = 期末，且期末与台账未核销余额一致。
      const auto statement =
          reports.finance.partner_statement(customer_key, 1, kMonthStart, kFarFuture);
      check(statement.partner_name == "测试客户档案", "对账单应取客户档案名称");
      check(statement.opening_cents == 0, "11-01 起期初应为 0");
      check(statement.increase_cents == 6000, "本期增加应为两笔应收加核销撤销 6000 分");
      check(statement.decrease_cents == 6500, "本期减少应为退货与两笔核销 6500 分");
      check(statement.closing_cents == -500, "期末余额应为 -500 分");
      check(statement.lines.size() == 6, "对账单应列出 3 笔单据与 3 笔核销");
      std::int64_t statement_outstanding = 0;
      for (const auto& row : finance.entries(1, customer_key)) {
        if (row.status != "VOIDED") statement_outstanding += row.outstanding_cents;
      }
      check(statement.closing_cents == statement_outstanding,
            "对账单期末应等于台账未核销余额");
      check(statement.lines.back().balance_cents == statement.closing_cents,
            "最后一行的余额应为期末余额");
      // 撤销收付款：按撤销当天入账、标注原单，并给出期间核销净额。
      check(statement.reverse_count == 1 && statement.reverse_cents == 1000,
            "对账单应统计 1 笔 1000 分的撤销收付款");
  return statement;
}

void stage_core_reports_part_3(MainFixture& f, SharedState& state, auto& statement) {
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
      auto& first_settlement = state.first_settlement;
      const auto& customer_key = state.customer_key;
      check(statement.settle_net_cents == 3500,
            "期间核销净额应为原收款 1000 + 合并收款 3500 − 撤销 1000");
      bool found_reverse_line = false;
      for (const auto& line : statement.lines) {
        if (!line.is_reverse) continue;
        found_reverse_line = line.reverses_no == first_settlement.settle_no &&
                             line.increase_cents == 1000;
      }
      check(found_reverse_line, "对账单撤销行应带原收款单号与冲回金额");

      const auto later_statement =
          reports.finance.partner_statement(customer_key, 1, kFarFuture, "");
      check(later_statement.opening_cents == -500 && later_statement.lines.empty() &&
                later_statement.closing_cents == -500,
            "期间之外的发生额应全部计入下一期期初");
}

void stage_core_reports(MainFixture& f, SharedState& state) {
  auto profits = stage_core_reports_part_1(f, state);
  auto statement = stage_core_reports_part_2(f, state, profits);
  stage_core_reports_part_3(f, state, statement);
}

}  // namespace xiaotu::test_core
