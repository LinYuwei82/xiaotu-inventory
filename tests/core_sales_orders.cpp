#include "core_stage.h"

namespace xiaotu::test_core {

void stage_sales_orders_part_3(MainFixture& f, SharedState& state, auto& order, auto& order_detail, auto& convert, auto& partial, auto& exceeded);
void stage_sales_orders_part_5(MainFixture& f, SharedState& state, auto& empty_converted);

auto stage_sales_orders_part_1(MainFixture& f, SharedState& state) {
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
      auto& ordered = state.ordered;
      // 销售订单：确认不动库存/流水，转出库受累计数量约束。
      ordered = items.create(xiaotu::gen::ItemRow{.code = "SO001", .name = "订单商品"});
      f.make_doc("PUR_IN", ordered.id, q(10), 500);
      const auto ordered_before = f.balance_of(ordered.id);
      const auto ordered_ledger_before = stock.ledger(ordered.id).size();

      xiaotu::DocInput order_input;
      order_input.doc_type = "SAL_ORDER";
      order_input.warehouse_id = warehouse_list.at(0).id;
      order_input.doc_date = kToday;
      order_input.partner = "订单客户";
      order_input.remark = "订单备注A";
      order_input.lines.push_back(
          {.item_id = ordered.id, .qty = q(6), .price_cents = 1500});
      const auto order = documents.save_and_approve(order_input);
      check(order.doc_no.rfind("XSDD", 0) == 0, "销售订单单号应以 XSDD 开头");
      auto order_detail = documents.detail(order.id);
      check(order_detail.order_status == "CONFIRMED", "保存并确认后订单应为 CONFIRMED");
      check(f.balance_of(ordered.id).qty == ordered_before.qty,
            "订单确认不应改变库存数量");
      check(f.balance_of(ordered.id).amount_cents == ordered_before.amount_cents,
            "订单确认不应改变库存金额");
      check(stock.ledger(ordered.id).size() == ordered_ledger_before,
            "订单确认不应写库存流水");
      check(documents.list("SAL_ORDER").at(0).order_status == "CONFIRMED",
            "订单列表应返回 order_status");
  return std::tuple{ordered_before, order, order_detail};
}

auto stage_sales_orders_part_2(MainFixture& f, SharedState& state, auto& ordered_before, auto& order, auto& order_detail) {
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
      auto& ordered = state.ordered;
      const std::int64_t order_line_id = order_detail.lines.at(0).id;
      check(order_detail.lines.at(0).qty - order_detail.lines.at(0).converted_qty == q(6),
            "订单行剩余数量应为 6");

      xiaotu::OrderConvertInput convert;
      convert.lines.push_back({.order_line_id = order_line_id, .qty = q(4)});
      const auto partial = documents.convert_order(order.id, convert);
      check(partial.doc_no.rfind("XSCK", 0) == 0, "转出库应生成销售出库单");
      check(documents.detail(partial.doc_id).remark == "订单备注A",
            "转出应原样继承订单备注，不拼来源单号");
      // 订单确认后没有界面改备注的入口；这里直接改库，模拟「之后订单备注变了」。
      db.write([&](xiaotu::Conn& conn) {
        xiaotu::Stmt changed(conn, "UPDATE doc_header SET remark = '订单备注B' WHERE id = ?;");
        changed.bind(1, order.id).run();
      });
      check(documents.detail(partial.doc_id).remark == "订单备注A",
            "订单备注后改不应影响已生成的下游单据");
      bool downstream_rejected = false;
      try {
        documents.convert_order(partial.doc_id, convert);
      } catch (const xiaotu::AppError& error) {
        downstream_rejected = error.code() == "INVALID_INPUT" &&
                              std::string(error.what()).find("不是订单") != std::string::npos;
      }
      check(downstream_rejected, "下游单据不能再往下派生，备注只传一层");
      order_detail = documents.detail(order.id);
      check(order_detail.order_status == "CONFIRMED" &&
                order_detail.lines.at(0).converted_qty == q(4),
            "部分转出后订单应保持 CONFIRMED 且累计 4 件");
      check(f.balance_of(ordered.id).qty == ordered_before.qty - q(4),
            "转出库应实际扣减库存");

      convert.lines.at(0).qty = q(3);
      bool exceeded = false;
      try {
        documents.convert_order(order.id, convert);
      } catch (const xiaotu::AppError& error) {
        exceeded = error.code() == "ORDER_QTY_EXCEEDED";
      }
  return std::tuple{order_line_id, convert, partial, exceeded};
}

void stage_sales_orders_part_3(MainFixture& f, SharedState& state, auto& order, auto& order_detail, auto& convert, auto& partial, auto& exceeded) {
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
      auto& ordered = state.ordered;
      check(exceeded, "累计转出超过订单数量应拒绝");

      convert.lines.at(0).qty = q(2);
      const auto full = documents.convert_order(order.id, convert);
      check(full.order_status == "CONVERTED", "全部转出后订单应为 CONVERTED");
      check(documents.detail(full.doc_id).remark == "订单备注B",
            "后续转出应取生成时刻的订单备注快照");
      bool no_more = false;
      try {
        documents.convert_order(order.id, convert);
      } catch (const xiaotu::AppError& error) {
        no_more = error.code() == "INVALID_STATUS";
      }
      check(no_more, "已全部转出的订单应拒绝继续转出");

      // 模拟用户把下游单据的备注手工改过：反审核 + 重转不应覆盖它。
      db.write([&](xiaotu::Conn& conn) {
        xiaotu::Stmt edited(
            conn, "UPDATE doc_header SET remark = '手工改备注' WHERE id = ?;");
        edited.bind(1, partial.doc_id).run();
      });
      documents.reverse(partial.doc_id);
      check(documents.detail(partial.doc_id).remark == "手工改备注",
            "反审核不应改动下游单据备注");
      order_detail = documents.detail(order.id);
      check(order_detail.order_status == "CONFIRMED" &&
                order_detail.lines.at(0).converted_qty == q(2),
            "反审核出库单应释放对应订单数量");
      convert.lines.at(0).qty = q(2);
      const auto reconverted = documents.convert_order(order.id, convert);
      check(documents.detail(partial.doc_id).remark == "手工改备注",
            "重转不应覆盖旧单被人手工改过的备注");
      check(documents.detail(reconverted.doc_id).remark == "订单备注B",
            "重转生成的新单取当时的订单备注");

      // D1：下推幂等键——同一 request_id 重复提交只生成一张下游单据，
      // converted_qty 只计一次，避免双击/网络重试造成双计。
}

auto stage_sales_orders_part_4(MainFixture& f, SharedState& state, auto& order, auto& order_detail, auto& order_line_id, auto& convert) {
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
      auto& ordered = state.ordered;
      {
        xiaotu::OrderConvertInput dup;
        dup.request_id = "convert-dup-1";
        dup.lines.push_back({.order_line_id = order_line_id, .qty = q(1)});
        const auto first_dup = documents.convert_order(order.id, dup);
        const auto second_dup = documents.convert_order(order.id, dup);
        check(second_dup.doc_id == first_dup.doc_id &&
                  second_dup.doc_no == first_dup.doc_no,
              "相同 request_id 重复下推应返回首张单据");
        order_detail = documents.detail(order.id);
        check(order_detail.lines.at(0).converted_qty == q(5) &&
                  order_detail.order_status == "CONFIRMED",
              "重复下推不应累计 converted_qty（应停在 5，剩 1 件）");
      }

      documents.close_order(order.id);
      check(documents.detail(order.id).order_status == "CLOSED", "订单应可关闭");
      bool closed_rejected = false;
      convert.lines.at(0).qty = q(1);
      try {
        documents.convert_order(order.id, convert);
      } catch (const xiaotu::AppError& error) {
        closed_rejected = error.code() == "INVALID_STATUS";
      }
      check(closed_rejected, "关闭后应拒绝转出");

      // 空备注：转出后目标单仍为空串，不产生「由订单…转入」之类的文本。
      xiaotu::DocInput empty_order_input;
      empty_order_input.doc_type = "SAL_ORDER";
      empty_order_input.warehouse_id = warehouse_list.at(0).id;
      empty_order_input.doc_date = kToday;
      empty_order_input.partner = "空备注客户";
      empty_order_input.lines.push_back(
          {.item_id = ordered.id, .qty = q(1), .price_cents = 1500});
      const auto empty_order = documents.save_and_approve(empty_order_input);
      const std::int64_t empty_order_line = documents.detail(empty_order.id).lines.at(0).id;
      xiaotu::OrderConvertInput empty_convert;
      empty_convert.lines.push_back({.order_line_id = empty_order_line, .qty = q(1)});
      const auto empty_converted = documents.convert_order(empty_order.id, empty_convert);
  return empty_converted;
}

void stage_sales_orders_part_5(MainFixture& f, SharedState& state, auto& empty_converted) {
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
      auto& ordered = state.ordered;
      check(documents.detail(empty_converted.doc_id).remark.empty(),
            "空备注订单转出后目标单备注仍为空");
}

void stage_sales_orders(MainFixture& f, SharedState& state) {
  auto [ordered_before, order, order_detail] = stage_sales_orders_part_1(f, state);
  auto [order_line_id, convert, partial, exceeded] = stage_sales_orders_part_2(f, state, ordered_before, order, order_detail);
  stage_sales_orders_part_3(f, state, order, order_detail, convert, partial, exceeded);
  auto empty_converted = stage_sales_orders_part_4(f, state, order, order_detail, order_line_id, convert);
  stage_sales_orders_part_5(f, state, empty_converted);
}

}  // namespace xiaotu::test_core
