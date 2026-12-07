#include "core_stage.h"

namespace xiaotu::test_core {

void stage_purchase_weighted_cost(MainFixture& f, SharedState& state) {
      auto& items = f.items;
      auto& documents = f.documents;
      auto& stock = f.stock;
      auto& warehouse_list = f.warehouse_list;
      auto& purchased = state.purchased;
      // 采购入库：按单据金额入账，出库成本走移动加权平均。
      purchased = items.create(xiaotu::gen::ItemRow{.code = "P001", .name = "采购商品"});

      const auto first_purchase = f.make_doc("PUR_IN", purchased.id, q(10), 1000);
      check(first_purchase.doc_no.rfind("CGRK", 0) == 0, "采购入库单号应以 CGRK 开头");
      auto purchased_balance = f.balance_of(purchased.id);
      check(purchased_balance.qty == q(10), "采购入库后数量应为 10");
      check(purchased_balance.amount_cents == 10000, "采购入库后金额应为 10000 分");

      f.make_doc("PUR_IN", purchased.id, q(10), 1400);
      purchased_balance = f.balance_of(purchased.id);
      check(purchased_balance.qty == q(20), "两笔入库后数量应为 20");
      check(purchased_balance.amount_cents == 24000, "两笔入库后金额应为 24000 分");

      // 出库 5 件，成本 = 24000 * 5 / 20 = 6000 分，结存应为 15 件 / 18000 分。
      xiaotu::DocInput sale;
      sale.doc_type = "SAL_OUT";
      sale.warehouse_id = warehouse_list.at(0).id;
      sale.doc_date = kToday;
      sale.lines.push_back(xiaotu::DocLineInput{.item_id = purchased.id, .qty = q(5),
                                                .price_cents = 2000});
      const auto sale_doc = documents.save_and_approve(sale);
      purchased_balance = f.balance_of(purchased.id);
      check(purchased_balance.qty == q(15), "加权平均出库后数量应为 15");
      check(purchased_balance.amount_cents == 18000, "加权平均出库后金额应为 18000 分");

      documents.reverse(sale_doc.id);
      purchased_balance = f.balance_of(purchased.id);
      check(purchased_balance.qty == q(20) && purchased_balance.amount_cents == 24000,
            "反审核出库后应回到 20 件 / 24000 分");

      documents.reverse(first_purchase.id);
      purchased_balance = f.balance_of(purchased.id);
      check(purchased_balance.qty == q(10), "反审核首笔入库后数量应为 10");
      check(purchased_balance.amount_cents == 14000, "反审核首笔入库后金额应为 14000 分");
      check(stock.ledger(purchased.id).size() == 5,
            "采购入库链路应保留原流水并追加 REVERSE（共 5 条）");

      const auto purchase_docs = documents.list("PUR_IN");
      int voided_purchases = 0;
      for (const auto& doc : purchase_docs) {
        if (doc.status == "VOIDED") ++voided_purchases;
      }
      check(purchase_docs.size() == 3 && voided_purchases == 2,
            "应有三张采购入库单，期初与首笔采购被反审核为 VOIDED");
}

}  // namespace xiaotu::test_core
