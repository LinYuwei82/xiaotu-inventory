#include "core_stage.h"

namespace xiaotu::test_core {

void stage_transfer_stocktake_part_3(MainFixture& f, SharedState& state, auto& counted, auto& surplus);

auto stage_transfer_stocktake_part_1(MainFixture& f, SharedState& state) {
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
      auto& purchased = state.purchased;
      // 调拨：源仓出、目标仓入，同一事务；不足时整单拒绝。
      const auto aux = warehouses.create(
          xiaotu::gen::WarehouseRow{.code = "AUX", .name = "分仓"});

      xiaotu::DocInput transfer;
      transfer.doc_type = "STK_TRF";
      transfer.warehouse_id = warehouse_list.at(0).id;
      transfer.target_warehouse_id = aux.id;
      transfer.doc_date = kToday;
      transfer.lines.push_back(
          xiaotu::DocLineInput{.item_id = purchased.id, .qty = q(4), .price_cents = 0});
      const auto transfer_doc = documents.save_and_approve(transfer);
      check(transfer_doc.doc_no.rfind("DBD", 0) == 0, "调拨单号应以 DBD 开头");
      auto source_balance = f.balance_in("主仓库", purchased.id);
      auto target_balance = f.balance_in("分仓", purchased.id);
      check(source_balance.qty == q(6) && source_balance.amount_cents == 8400,
            "调拨后源仓应为 6 件 / 8400 分");
      check(target_balance.qty == q(4) && target_balance.amount_cents == 5600,
            "调拨后目标仓应为 4 件 / 5600 分");

      bool over_transfer_rejected = false;
      try {
        xiaotu::DocInput too_much = transfer;
        too_much.lines.clear();
        too_much.lines.push_back(
            xiaotu::DocLineInput{.item_id = purchased.id, .qty = q(999), .price_cents = 0});
        documents.save_and_approve(too_much);
      } catch (const xiaotu::AppError& error) {
        over_transfer_rejected = error.code() == "STOCK_INSUFFICIENT";
      }
  return std::tuple{transfer_doc, source_balance, target_balance, over_transfer_rejected};
}

auto stage_transfer_stocktake_part_2(MainFixture& f, SharedState& state, auto& transfer_doc, auto& source_balance, auto& target_balance, auto& over_transfer_rejected) {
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
      auto& purchased = state.purchased;
      check(over_transfer_rejected, "调拨数量超过源仓结存应被拒绝");

      documents.reverse(transfer_doc.id);
      source_balance = f.balance_in("主仓库", purchased.id);
      target_balance = f.balance_in("分仓", purchased.id);
      check(source_balance.qty == q(10) && source_balance.amount_cents == 14000,
            "反审核调拨后源仓应回到 10 件 / 14000 分");
      check(target_balance.qty == q(0) && target_balance.amount_cents == 0,
            "反审核调拨后目标仓应清零");

      // 盘点：明细为实盘数，差额生成调整流水。
      xiaotu::DocInput stocktake;
      stocktake.doc_type = "STK_CNT";
      stocktake.warehouse_id = warehouse_list.at(0).id;
      stocktake.doc_date = kToday;
      stocktake.lines.push_back(
          xiaotu::DocLineInput{.item_id = purchased.id, .qty = q(7), .price_cents = 0});
      const auto stocktake_doc = documents.save_and_approve(stocktake);
      check(stocktake_doc.doc_no.rfind("PDD", 0) == 0, "盘点单号应以 PDD 开头");
      auto counted = f.balance_of(purchased.id);
      check(counted.qty == q(7) && counted.amount_cents == 9800,
            "盘亏 3 件后应为 7 件 / 9800 分");
      check(stock.ledger(purchased.id).front().biz_type == "STK_CNT_OUT" &&
                stock.ledger(purchased.id).front().qty == q(-3),
            "盘亏应写 STK_CNT_OUT 流水且数量为负");

      documents.reverse(stocktake_doc.id);
      counted = f.balance_of(purchased.id);
      check(counted.qty == q(10) && counted.amount_cents == 14000, "反审核盘点后应回到 10 件 / 14000 分");
      check(stock.ledger(purchased.id).front().biz_type == "STK_CNT_OUT_REVERSE" &&
                stock.ledger(purchased.id).front().qty == q(3),
            "盘亏反审核应写 STK_CNT_OUT_REVERSE 且数量回正");

      xiaotu::DocInput surplus;
      surplus.doc_type = "STK_CNT";
  return std::tuple{counted, surplus};
}

void stage_transfer_stocktake_part_3(MainFixture& f, SharedState& state, auto& counted, auto& surplus) {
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
      auto& purchased = state.purchased;
      surplus.warehouse_id = warehouse_list.at(0).id;
      surplus.doc_date = kToday;
      surplus.lines.push_back(
          xiaotu::DocLineInput{.item_id = purchased.id, .qty = q(12), .price_cents = 0});
      const auto surplus_doc = documents.save_and_approve(surplus);
      counted = f.balance_of(purchased.id);
      check(counted.qty == q(12) && counted.amount_cents == 16800,
            "盘盈 2 件后应为 12 件 / 16800 分");
      check(stock.ledger(purchased.id).front().biz_type == "STK_CNT_IN" &&
                stock.ledger(purchased.id).front().qty == q(2),
            "盘盈应写 STK_CNT_IN 流水且数量为正");
      {
        xiaotu::CostRecalcService recalc(db);
        check(recalc.recalculate(purchased.id).difference_count == 0,
              "盘盈后成本重算应无差异");
      }
      documents.reverse(surplus_doc.id);
      check(f.balance_of(purchased.id).qty == q(10), "反审核盘盈后应回到 10 件");
      check(stock.ledger(purchased.id).front().biz_type == "STK_CNT_IN_REVERSE" &&
                stock.ledger(purchased.id).front().qty == q(-2),
            "盘盈反审核应写 STK_CNT_IN_REVERSE 且数量为负");

      bool negative_stocktake_rejected = false;
      try {
        xiaotu::DocInput negative = surplus;
        negative.lines.clear();
        negative.lines.push_back(
            xiaotu::DocLineInput{.item_id = purchased.id, .qty = q(-1), .price_cents = 0});
        documents.save_and_approve(negative);
      } catch (const xiaotu::AppError& error) {
        negative_stocktake_rejected = error.code() == "INVALID_INPUT";
      }
      check(negative_stocktake_rejected, "实盘数量为负数应被拒绝");
}

void stage_transfer_stocktake(MainFixture& f, SharedState& state) {
  auto [transfer_doc, source_balance, target_balance, over_transfer_rejected] = stage_transfer_stocktake_part_1(f, state);
  auto [counted, surplus] = stage_transfer_stocktake_part_2(f, state, transfer_doc, source_balance, target_balance, over_transfer_rejected);
  stage_transfer_stocktake_part_3(f, state, counted, surplus);
}

}  // namespace xiaotu::test_core
