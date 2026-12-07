#include "core_stage.h"

namespace xiaotu::test_core {

void stage_purchase_orders_part_4(MainFixture& f, SharedState& state, auto& purchase_order, auto& purchase_convert, auto& purchase_closed_rejected);

auto stage_purchase_orders_part_1(MainFixture& f, SharedState& state) {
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
      // 采购订单：确认不动库存/往来，下推生成采购入库，支持分批与改价。
      auto purchase_item =
          items.create(xiaotu::gen::ItemRow{.code = "PO001", .name = "采购订单商品"});
      auto ap_entries = [&](std::int64_t doc_id) {
        std::int64_t count = 0;
        db.read([&](xiaotu::Conn& conn) {
          xiaotu::Stmt stmt(conn, "SELECT COUNT(*) FROM ar_ap_entry WHERE doc_id = ?;");
          stmt.bind(1, doc_id);
          if (stmt.step()) count = stmt.i64(0);
        });
        return count;
      };

      xiaotu::DocInput purchase_order_input;
      purchase_order_input.doc_type = "PUR_ORDER";
      purchase_order_input.warehouse_id = warehouse_list.at(0).id;
      purchase_order_input.doc_date = kToday;
      purchase_order_input.partner = "订单供应商";
      purchase_order_input.remark = "采购订单备注";
      purchase_order_input.lines.push_back(
          {.item_id = purchase_item.id, .qty = q(10), .price_cents = 800});
      const auto purchase_order = documents.save_and_approve(purchase_order_input);
      check(purchase_order.doc_no.rfind("CGDD", 0) == 0, "采购订单单号应以 CGDD 开头");
      auto purchase_detail = documents.detail(purchase_order.id);
      check(purchase_detail.order_status == "CONFIRMED", "采购订单确认后应为 CONFIRMED");
      check(purchase_detail.partner == "订单供应商", "采购订单应保存供应商名称快照");
      const auto* sales_order_print = xiaotu::find_print_target("DOC", "SAL_ORDER");
      const auto* purchase_order_print = xiaotu::find_print_target("DOC", "PUR_ORDER");
      bool same_print_columns = sales_order_print != nullptr && purchase_order_print != nullptr &&
                                sales_order_print->columns.size() ==
                                    purchase_order_print->columns.size();
  return std::tuple{purchase_item, ap_entries, purchase_order, purchase_detail, sales_order_print, purchase_order_print, same_print_columns};
}

auto stage_purchase_orders_part_2(MainFixture& f, SharedState& state, auto& purchase_item, auto& ap_entries, auto& purchase_order, auto& purchase_detail, auto& sales_order_print, auto& purchase_order_print, auto& same_print_columns) {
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
      if (same_print_columns) {
        for (std::size_t i = 0; i < sales_order_print->columns.size(); ++i) {
          if (sales_order_print->columns[i].label != purchase_order_print->columns[i].label) {
            same_print_columns = false;
            break;
          }
        }
      }
      check(purchase_order_print != nullptr && purchase_order_print->name == "采购订单" &&
                same_print_columns,
            "采购订单打印目标与销售订单列应一致");
      check(f.balance_of(purchase_item.id).qty == 0, "采购订单确认不应改变库存");
      check(stock.ledger(purchase_item.id).empty(), "采购订单确认不应写库存流水");
      check(ap_entries(purchase_order.id) == 0, "采购订单确认不应产生应付");
      const std::int64_t purchase_line_id = purchase_detail.lines.at(0).id;

      xiaotu::OrderConvertInput purchase_convert;
      purchase_convert.lines.push_back(
          {.order_line_id = purchase_line_id, .qty = q(4), .price_cents = 900});
      const auto first_receipt = documents.convert_order(purchase_order.id, purchase_convert);
      check(first_receipt.doc_no.rfind("CGRK", 0) == 0, "下推应生成采购入库单");
      check(documents.detail(first_receipt.doc_id).remark == "采购订单备注",
            "采购订单转入库同样继承备注");
      purchase_detail = documents.detail(purchase_order.id);
      check(purchase_detail.order_status == "CONFIRMED" &&
                purchase_detail.lines.at(0).converted_qty == q(4),
            "部分入库后订单应保持 CONFIRMED 且累计 4 件");
      check(f.balance_of(purchase_item.id).qty == q(4), "采购入库应增加库存");
      check(f.balance_of(purchase_item.id).amount_cents == 3600,
            "下推单价覆盖应只影响入库单金额（4 × 900）");
      check(ap_entries(first_receipt.doc_id) == 1, "采购入库应生成应付");
      check(documents.detail(purchase_order.id).total_amount_cents == 8000,
            "下推改价不应回写订单金额");
      const auto purchase_list = documents.list("PUR_ORDER");
      check(purchase_list.size() == 1 && purchase_list.front().converted_qty == q(4),
            "采购订单列表应返回累计已下推数量");

      purchase_convert.lines.at(0).qty = q(7);
  return std::tuple{purchase_convert, first_receipt};
}

auto stage_purchase_orders_part_3(MainFixture& f, SharedState& state, auto& purchase_item, auto& purchase_order, auto& purchase_detail, auto& purchase_convert, auto& first_receipt) {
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
      purchase_convert.lines.at(0).price_cents = -1;
      bool purchase_exceeded = false;
      try {
        documents.convert_order(purchase_order.id, purchase_convert);
      } catch (const xiaotu::AppError& error) {
        purchase_exceeded = error.code() == "ORDER_QTY_EXCEEDED";
      }
      check(purchase_exceeded, "采购累计入库超过订单数量应拒绝");
      check(f.balance_of(purchase_item.id).qty == q(4), "超量拒绝后库存不应变化");

      purchase_convert.lines.at(0).qty = q(6);
      const auto second_receipt = documents.convert_order(purchase_order.id, purchase_convert);
      check(second_receipt.order_status == "CONVERTED", "全部入库后订单应为 CONVERTED");
      check(f.balance_of(purchase_item.id).qty == q(10), "两次入库应累计到订单数量");
      check(f.balance_of(purchase_item.id).amount_cents == 8400,
            "第二次应按订单原价 800 入库");
      bool purchase_no_more = false;
      try {
        documents.convert_order(purchase_order.id, purchase_convert);
      } catch (const xiaotu::AppError& error) {
        purchase_no_more = error.code() == "INVALID_STATUS";
      }
      check(purchase_no_more, "已全部入库的订单应拒绝继续下推");

      documents.reverse(first_receipt.doc_id);
      purchase_detail = documents.detail(purchase_order.id);
      check(purchase_detail.order_status == "CONFIRMED" &&
                purchase_detail.lines.at(0).converted_qty == q(6),
            "反审核入库单应释放对应订单数量");
      check(f.balance_of(purchase_item.id).qty == q(6), "反审核后库存应回到 6 件");

      documents.close_order(purchase_order.id);
      check(documents.detail(purchase_order.id).order_status == "CLOSED",
            "部分入库的采购订单应可手工关闭");
      purchase_convert.lines.at(0).qty = q(1);
      bool purchase_closed_rejected = false;
  return purchase_closed_rejected;
}

void stage_purchase_orders_part_4(MainFixture& f, SharedState& state, auto& purchase_order, auto& purchase_convert, auto& purchase_closed_rejected) {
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
      try {
        documents.convert_order(purchase_order.id, purchase_convert);
      } catch (const xiaotu::AppError& error) {
        purchase_closed_rejected = error.code() == "INVALID_STATUS";
      }
      check(purchase_closed_rejected, "关闭后的采购订单应拒绝下推");
}

void stage_purchase_orders(MainFixture& f, SharedState& state) {
  auto [purchase_item, ap_entries, purchase_order, purchase_detail, sales_order_print, purchase_order_print, same_print_columns] = stage_purchase_orders_part_1(f, state);
  auto [purchase_convert, first_receipt] = stage_purchase_orders_part_2(f, state, purchase_item, ap_entries, purchase_order, purchase_detail, sales_order_print, purchase_order_print, same_print_columns);
  auto purchase_closed_rejected = stage_purchase_orders_part_3(f, state, purchase_item, purchase_order, purchase_detail, purchase_convert, first_receipt);
  stage_purchase_orders_part_4(f, state, purchase_order, purchase_convert, purchase_closed_rejected);
}

}  // namespace xiaotu::test_core
