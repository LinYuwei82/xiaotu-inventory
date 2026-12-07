#include "core_stage.h"

namespace xiaotu::test_core {

void stage_customer_finance_part_3(MainFixture& f, SharedState& state, auto& customer_return);

auto stage_customer_finance_part_1(MainFixture& f, SharedState& state) {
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
      auto& supplier = state.supplier;
      auto& customer = state.customer;
      const auto& customer_key = state.customer_key;
      // 客户档案与往来台账：销售应收、采购应付，退货红字，反审核作废。
      customer = customers.create(
          xiaotu::gen::CustomerRow{.code = "KH001", .name = "测试客户档案"});
      check(customer.id > 0 && customer.name == "测试客户档案", "客户应创建成功");
      sales_item =
          items.create(xiaotu::gen::ItemRow{.code = "F001", .name = "往来商品", .unit_id = 1});
      {
      xiaotu::DocInput opening;
        opening.doc_type = "PUR_IN";
        opening.warehouse_id = warehouse_list.at(0).id;
        opening.doc_date = kToday;
        opening.partner = "期初供应商";
        opening.lines.push_back(
            xiaotu::DocLineInput{.item_id = sales_item.id, .qty = q(10), .price_cents = 1000});
        documents.save_and_approve(opening);
      }

      xiaotu::DocInput customer_sale;
      customer_sale.doc_type = "SAL_OUT";
      customer_sale.warehouse_id = warehouse_list.at(0).id;
      customer_sale.doc_date = kToday;
      customer_sale.partner_id = customer.id;
      customer_sale.partner = "手工名称应被档案覆盖";
      customer_sale.lines.push_back(
          xiaotu::DocLineInput{.item_id = sales_item.id, .qty = q(2), .price_cents = 2000});
      const auto customer_sale_doc = documents.save_and_approve(customer_sale);
      state.customer_key = "C:" + std::to_string(customer.id);
  return customer_sale_doc;
}

auto stage_customer_finance_part_2(MainFixture& f, SharedState& state, auto& customer_sale_doc) {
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
      auto& supplier = state.supplier;
      auto& customer = state.customer;
      const auto& customer_key = state.customer_key;
      const auto ar_rows = finance.entries(1, customer_key);
      check(ar_rows.size() == 1, "销售出库应生成一条应收记录");
      check(ar_rows.at(0).amount_cents == 4000 && ar_rows.at(0).outstanding_cents == 4000,
            "应收金额应为 4000 分且未核销");
      check(ar_rows.at(0).partner_id == customer.id && ar_rows.at(0).partner_name == "测试客户档案",
            "应收应引用客户档案");
      db.read([&](xiaotu::Conn& conn) {
        xiaotu::Stmt key(conn, "SELECT partner_key FROM ar_ap_entry WHERE doc_id = ?;");
        key.bind(1, customer_sale_doc.id);
        check(key.step() && key.text(0) == "P:" + std::to_string(customer.id),
              "销售应收键应写作 P:{partner_id}");
        xiaotu::Stmt sale_header(conn,
                                 "SELECT partner_id, customer_id FROM doc_header WHERE id = ?;");
        sale_header.bind(1, customer_sale_doc.id);
        check(sale_header.step() && sale_header.i64(0) == customer.id &&
                  sale_header.i64(1) == customer.id,
              "销售单据应同时写 partner_id 与 customer_id");
        xiaotu::Stmt origin(conn, "SELECT origin FROM partner WHERE id = ?;");
        origin.bind(1, customer.id);
        check(origin.step() && origin.text(0) == "AUTO_ARCHIVE",
              "自动补建的客户 partner 应标记 AUTO_ARCHIVE");
      });
      check(documents.detail(customer_sale_doc.id).partner == "测试客户档案",
            "销售单据应取客户档案名称");

      documents.reverse(customer_sale_doc.id);
      // 列表默认排除作废台账，与账龄口径一致；显式按状态查询仍可看到历史。
      const auto after_void = finance.entries(1, customer_key);
      check(after_void.empty(), "反审核后应收记录不应再出现在未结列表中");
      const auto voided_rows = finance.entries(1, customer_key, "VOIDED");
      check(voided_rows.size() == 1 && voided_rows.at(0).doc_id == customer_sale_doc.id,
            "显式按 VOIDED 状态查询应能看到已作废记录");

      xiaotu::DocInput customer_return;
      customer_return.doc_type = "SAL_RET";
      customer_return.warehouse_id = warehouse_list.at(0).id;
      customer_return.doc_date = kToday;
      customer_return.partner_id = customer.id;
  return customer_return;
}

void stage_customer_finance_part_3(MainFixture& f, SharedState& state, auto& customer_return) {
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
      auto& supplier = state.supplier;
      auto& customer = state.customer;
      const auto& customer_key = state.customer_key;
      customer_return.lines.push_back(
          xiaotu::DocLineInput{.item_id = sales_item.id, .qty = q(1), .price_cents = 2000});
      documents.save_and_approve(customer_return);
      check(finance.entries(1, customer_key).at(0).amount_cents == -2000,
            "销售退货应生成负数应收（红字）");

      const auto ap_rows = finance.entries(-1, "S:" + std::to_string(supplier.id));
      std::int64_t ap_total = 0;
      for (const auto& row : ap_rows) ap_total += row.amount_cents;
      check(ap_rows.size() == 2 && ap_total == 1500,
            "同一供应商两张采购入库都应生成应付记录");
}

void stage_customer_finance(MainFixture& f, SharedState& state) {
  auto customer_sale_doc = stage_customer_finance_part_1(f, state);
  auto customer_return = stage_customer_finance_part_2(f, state, customer_sale_doc);
  stage_customer_finance_part_3(f, state, customer_return);
}

}  // namespace xiaotu::test_core
