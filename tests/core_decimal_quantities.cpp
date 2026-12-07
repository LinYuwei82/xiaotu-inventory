#include "core_stage.h"

namespace xiaotu::test_core {

void stage_decimal_quantities(MainFixture& f, SharedState& state) {
      auto& db = f.db;
      auto& items = f.items;
      auto& documents = f.documents;
      auto& stock = f.stock;
      auto& warehouse_list = f.warehouse_list;
      auto& decimal_item = state.decimal_item;
      auto& purchased = state.purchased;

      // 数量小数：千克 3 位；金额仍按行金额四舍五入到分。
      check(xiaotu::qty_text(xiaotu::qty_from_int(5)) == "5", "整数数量展示不应带小数点");
      check(xiaotu::qty_text(105000) == "10.5", "定点数量应去掉末尾 0");
      check(xiaotu::mul_qty_price(15000, 2000) == 3000, "1.5 × ¥20.00 应为 30.00 元");
      check(!xiaotu::parse_qty("1.2345", 3).has_value(), "千克不应接受 4 位小数");
      check(xiaotu::qty_fits_decimals(105000, 3), "10.5 千克应满足 3 位精度");

      decimal_item = items.create(
          xiaotu::gen::ItemRow{.code = "KG001", .name = "散装面粉", .unit_id = 7});
      check(decimal_item.unit == "千克", "引用千克单位时应回填单位名称");

      f.make_doc("PUR_IN", decimal_item.id, 105000, 1234);
      auto decimal_balance = f.balance_of(decimal_item.id);
      check(decimal_balance.qty == 105000 && decimal_balance.amount_cents == 12957,
            "10.5 千克 × 12.34 元应入账 129.57 元");

      f.make_doc("PUR_IN", decimal_item.id, 32500, 1200);
      decimal_balance = f.balance_of(decimal_item.id);
      check(decimal_balance.qty == 137500 && decimal_balance.amount_cents == 16857,
            "两次入库后应为 13.75 千克 / 168.57 元");

      f.make_doc("OTH_OUT", decimal_item.id, 40000, 2000);
      decimal_balance = f.balance_of(decimal_item.id);
      check(decimal_balance.qty == 97500 && decimal_balance.amount_cents == 11953,
            "出库 4 千克应结转 49.04 元成本");

      // 盘点实盘 0 必须允许：货卖光是正常业务。
      xiaotu::DocInput empty_count;
      empty_count.doc_type = "STK_CNT";
      empty_count.warehouse_id = warehouse_list.at(0).id;
      empty_count.doc_date = kToday;
      empty_count.lines.push_back(
          xiaotu::DocLineInput{.item_id = decimal_item.id, .qty = 0, .price_cents = 0});
      const auto empty_count_doc = documents.save_and_approve(empty_count);
      decimal_balance = f.balance_of(decimal_item.id);
      check(decimal_balance.qty == 0 && decimal_balance.amount_cents == 0,
            "实盘 0 应把账面数量与金额一起清零");
      documents.reverse(empty_count_doc.id);
      check(f.balance_of(decimal_item.id).qty == 97500, "反审核实盘 0 后应恢复 9.75 千克");

      bool decimal_rejected = false;
      try {
        f.make_doc("PUR_IN", decimal_item.id, 12345, 1000);  // 1.2345 千克
      } catch (const xiaotu::AppError& error) {
        decimal_rejected = error.code() == "INVALID_INPUT";
      }
      check(decimal_rejected, "超过单位精度的数量应被拒绝");
}

}  // namespace xiaotu::test_core
