#include "core_stage.h"

namespace xiaotu::test_core {

void stage_settlement_allocation_part_3(MainFixture& f, SharedState& state, auto& after_settle_reverse);

auto stage_settlement_allocation_part_1(MainFixture& f, SharedState& state) {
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
      auto& customer = state.customer;
      auto& first_settlement = state.first_settlement;
      const auto& customer_key = state.customer_key;
      // 核销：部分核销、多单合并、超额/重复拒绝、撤销用反向记录。
      const auto sale_a = [&] {
        xiaotu::DocInput doc;
        doc.doc_type = "SAL_OUT";
        doc.warehouse_id = warehouse_list.at(0).id;
        doc.doc_date = kToday;
        doc.partner_id = customer.id;
        doc.lines.push_back(
            xiaotu::DocLineInput{.item_id = sales_item.id, .qty = q(3), .price_cents = 1000});
        return documents.save_and_approve(doc);
      }();
      xiaotu::DocInput sale_b_input;
      sale_b_input.doc_type = "SAL_OUT";
      sale_b_input.warehouse_id = warehouse_list.at(0).id;
      sale_b_input.doc_date = kToday;
      sale_b_input.partner_id = customer.id;
      sale_b_input.lines.push_back(
          xiaotu::DocLineInput{.item_id = sales_item.id, .qty = q(2), .price_cents = 1000});
      const auto sale_b = documents.save_and_approve(sale_b_input);

      const auto entry_a = f.entry_of(state.customer_key, sale_a.id);
      const auto entry_b = f.entry_of(state.customer_key, sale_b.id);
      check(entry_a.amount_cents == 3000 && entry_b.amount_cents == 2000, "两笔应收金额应正确");

      state.first_settlement =
          f.make_settlement(1, customer_key, 1000, {{entry_a.id, 1000}}, "部分收款");
      check(first_settlement.settle_no.rfind("SK" + kTodayYmd + "-", 0) == 0,
            "收款单号应以 SK 开头");
      auto after_partial = f.entry_of(state.customer_key, sale_a.id);
  return std::tuple{sale_a, sale_b, entry_a, entry_b, after_partial};
}

auto stage_settlement_allocation_part_2(MainFixture& f, SharedState& state, auto& sale_a, auto& sale_b, auto& entry_a, auto& entry_b, auto& after_partial) {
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
      auto& customer = state.customer;
      auto& first_settlement = state.first_settlement;
      const auto& customer_key = state.customer_key;
      check(after_partial.settled_cents == 1000 && after_partial.outstanding_cents == 2000 &&
                after_partial.status == "PARTIAL",
            "部分核销后应剩 2000 分未核销");

      bool over_settle_rejected = false;
      try {
        f.make_settlement(1, customer_key, 3000, {{entry_a.id, 3000}}, "");
      } catch (const xiaotu::AppError& error) {
        over_settle_rejected = error.code() == "SETTLE_OVER";
      }
      check(over_settle_rejected, "超额核销应被拒绝");

      bool duplicate_allocation_rejected = false;
      try {
        f.make_settlement(1, customer_key, 200,
                        {{entry_a.id, 100}, {entry_a.id, 100}}, "");
      } catch (const xiaotu::AppError& error) {
        duplicate_allocation_rejected = error.code() == "INVALID_INPUT";
      }
      check(duplicate_allocation_rejected, "同一单据重复分摊应被拒绝");

      bool cross_partner_rejected = false;
      try {
        f.make_settlement(1, "C:999999", 100, {{entry_a.id, 100}}, "");
      } catch (const xiaotu::AppError& error) {
        cross_partner_rejected = error.code() == "INVALID_INPUT";
      }
      check(cross_partner_rejected, "跨往来单位核销应被拒绝");

      const auto merged = f.make_settlement(1, customer_key, 3500,
                                          {{entry_a.id, 2000}, {entry_b.id, 1500}},
                                          "合并收款");
      check(merged.amount_cents == 3500, "一次核销多张单应成功");
      check(f.entry_of(state.customer_key, sale_a.id).status == "SETTLED", "第一张单应核销完毕");
      check(f.entry_of(state.customer_key, sale_b.id).settled_cents == 1500 && f.entry_of(state.customer_key, sale_b.id).status == "PARTIAL",
            "第二张单应部分核销");

      settlements.reverse(first_settlement.id);
      const auto after_settle_reverse = f.entry_of(state.customer_key, sale_a.id);
  return after_settle_reverse;
}

void stage_settlement_allocation_part_3(MainFixture& f, SharedState& state, auto& after_settle_reverse) {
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
      auto& customer = state.customer;
      auto& first_settlement = state.first_settlement;
      const auto& customer_key = state.customer_key;
      check(after_settle_reverse.settled_cents == 2000 &&
                after_settle_reverse.outstanding_cents == 1000,
            "撤销核销后已核销金额应回退");

      bool double_settle_reverse_rejected = false;
      try {
        settlements.reverse(first_settlement.id);
      } catch (const xiaotu::AppError& error) {
        double_settle_reverse_rejected = error.code() == "INVALID_STATUS";
      }
      check(double_settle_reverse_rejected, "同一核销不能重复撤销");

      const auto settlement_rows = settlements.list(1, customer_key);
      check(settlement_rows.size() == 3, "应有核销、合并核销与撤销三条记录");
      check(settlement_rows.front().account_id == 1 && settlement_rows.front().method == "CASH",
            "收付款记录应带资金账户与结算方式");
}

void stage_settlement_allocation(MainFixture& f, SharedState& state) {
  auto [sale_a, sale_b, entry_a, entry_b, after_partial] = stage_settlement_allocation_part_1(f, state);
  auto after_settle_reverse = stage_settlement_allocation_part_2(f, state, sale_a, sale_b, entry_a, entry_b, after_partial);
  stage_settlement_allocation_part_3(f, state, after_settle_reverse);
}

}  // namespace xiaotu::test_core
