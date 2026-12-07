#include "core_stage.h"

namespace xiaotu::test_core {

void stage_returns_drafts_part_3(MainFixture& f, SharedState& state, auto& draft_input, auto& draft, auto& draft_detail);

auto stage_returns_drafts_part_1(MainFixture& f, SharedState& state) {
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
      auto& returned = state.returned;
      auto& sales_returned = state.sales_returned;
      auto& draft_item = state.draft_item;
      // 采购退货：先入库再退货，以及入库后部分退货。
      returned = items.create(xiaotu::gen::ItemRow{.code = "R001", .name = "退货商品"});
      f.make_doc("PUR_IN", returned.id, q(10), 1000);
      const auto purchase_return = f.make_doc("PUR_RET", returned.id, q(4), 1000);
      check(purchase_return.doc_no.rfind("CGTH", 0) == 0, "采购退货单号应以 CGTH 开头");
      auto returned_balance = f.balance_of(returned.id);
      check(returned_balance.qty == q(6) && returned_balance.amount_cents == 6000,
            "采购退货 4 件后应为 6 件 / 6000 分");

      const auto partial_return = f.make_doc("PUR_RET", returned.id, q(3), 1000);
      returned_balance = f.balance_of(returned.id);
      check(returned_balance.qty == q(3) && returned_balance.amount_cents == 3000,
            "部分退货再退 3 件后应为 3 件 / 3000 分");
      documents.reverse(partial_return.id);
      returned_balance = f.balance_of(returned.id);
      check(returned_balance.qty == q(6) && returned_balance.amount_cents == 6000,
            "反审核部分退货后应回到 6 件 / 6000 分");
      check(stock.ledger(returned.id).size() == 4,
            "采购退货链路应为入库 + 两次退货 + REVERSE 共 4 条流水");

      // 销售退货：先出库再退回，按成本单价入库。
      sales_returned = items.create(xiaotu::gen::ItemRow{.code = "S001", .name = "销退商品"});
      f.make_doc("PUR_IN", sales_returned.id, q(10), 1000);
      f.make_doc("SAL_OUT", sales_returned.id, q(4), 1500);
      const auto sales_return = f.make_doc("SAL_RET", sales_returned.id, q(2), 1000);
      check(sales_return.doc_no.rfind("XSTH", 0) == 0, "销售退货单号应以 XSTH 开头");
  return sales_return;
}

auto stage_returns_drafts_part_2(MainFixture& f, SharedState& state, auto& sales_return) {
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
      auto& returned = state.returned;
      auto& sales_returned = state.sales_returned;
      auto& draft_item = state.draft_item;
      auto sales_returned_balance = f.balance_of(sales_returned.id);
      check(sales_returned_balance.qty == q(8) && sales_returned_balance.amount_cents == 8000,
            "销售退货 2 件后应为 8 件 / 8000 分");
      documents.reverse(sales_return.id);
      sales_returned_balance = f.balance_of(sales_returned.id);
      check(sales_returned_balance.qty == q(6) && sales_returned_balance.amount_cents == 6000,
            "反审核销售退货后应回到 6 件 / 6000 分");

      // 草稿态：保存不写库存，审核时才在单事务内写流水。
      draft_item = items.create(xiaotu::gen::ItemRow{.code = "D001", .name = "草稿商品"});
      xiaotu::DocInput draft_input;
      draft_input.doc_type = "PUR_IN";
      draft_input.warehouse_id = warehouse_list.at(0).id;
      draft_input.doc_date = kToday;
      draft_input.partner = "草稿供应商";
      draft_input.lines.push_back(
          xiaotu::DocLineInput{.item_id = draft_item.id, .qty = q(5), .price_cents = 900});

      const auto draft = documents.save_draft(draft_input);
      check(draft.doc_no.rfind("CGRK", 0) == 0, "草稿也应取到正式单据号");
      check(stock.ledger(draft_item.id).empty(), "草稿不应写库存流水");
      auto draft_detail = documents.detail(draft.id);
      check(draft_detail.status == "DRAFT", "草稿状态应为 DRAFT");
      check(draft_detail.lines.size() == 1 && draft_detail.lines.at(0).qty == q(5),
            "草稿明细应保存");

      draft_input.lines.at(0).qty = q(7);
      draft_input.lines.at(0).price_cents = 1100;
      documents.update_draft(draft.id, draft_input);
      draft_detail = documents.detail(draft.id);
      check(draft_detail.lines.at(0).qty == q(7) && draft_detail.lines.at(0).price_cents == 1100,
            "草稿明细应可编辑");
      check(draft_detail.total_qty == q(7) && draft_detail.total_amount_cents == 7700,
            "草稿汇总金额应随明细更新");
  return std::tuple{draft_input, draft, draft_detail};
}

void stage_returns_drafts_part_3(MainFixture& f, SharedState& state, auto& draft_input, auto& draft, auto& draft_detail) {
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
      auto& returned = state.returned;
      auto& sales_returned = state.sales_returned;
      auto& draft_item = state.draft_item;
      check(stock.ledger(draft_item.id).empty(), "编辑草稿仍不应写库存流水");

      documents.approve(draft.id);
      draft_detail = documents.detail(draft.id);
      check(draft_detail.status == "APPROVED", "审核后状态应为 APPROVED");
      auto draft_balance = f.balance_of(draft_item.id);
      check(draft_balance.qty == q(7) && draft_balance.amount_cents == 7700,
            "审核草稿后应入库 7 件 / 7700 分");
      check(stock.ledger(draft_item.id).size() == 1, "审核草稿应写一条库存流水");

      bool draft_locked = false;
      try {
        documents.update_draft(draft.id, draft_input);
      } catch (const xiaotu::AppError& error) {
        draft_locked = error.code() == "INVALID_STATUS";
      }
      check(draft_locked, "已审核单据不应再允许编辑");

      bool draft_delete_locked = false;
      try {
        documents.delete_draft(draft.id);
      } catch (const xiaotu::AppError& error) {
        draft_delete_locked = error.code() == "INVALID_STATUS";
      }
      check(draft_delete_locked, "已审核单据不应允许按草稿删除");

      const auto second_draft = documents.save_draft(draft_input);
      documents.delete_draft(second_draft.id);
      bool draft_deleted = false;
      try {
        documents.detail(second_draft.id);
      } catch (const xiaotu::AppError& error) {
        draft_deleted = error.code() == "NOT_FOUND";
      }
      check(draft_deleted, "删除草稿后应查不到该单据");
}

void stage_returns_drafts(MainFixture& f, SharedState& state) {
  auto sales_return = stage_returns_drafts_part_1(f, state);
  auto [draft_input, draft, draft_detail] = stage_returns_drafts_part_2(f, state, sales_return);
  stage_returns_drafts_part_3(f, state, draft_input, draft, draft_detail);
}

}  // namespace xiaotu::test_core
