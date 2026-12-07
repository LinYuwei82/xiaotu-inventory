#include "core_stage.h"

namespace xiaotu::test_core {

void stage_other_documents_part_3(MainFixture& f, SharedState& state, auto& other, auto& other_in, auto& other_in_doc, auto& other_out, auto& other_out_doc);
void stage_other_documents_part_4(MainFixture& f, SharedState& state, auto& other, auto& other_out);

auto stage_other_documents_part_1(MainFixture& f, SharedState& state) {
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
      // 其他入库/出库：入库按手工单价，出库按移动加权平均，且不产生往来。
      auto other = items.create(xiaotu::gen::ItemRow{.code = "O001", .name = "其他商品"});
      xiaotu::DocInput other_in;
      other_in.doc_type = "OTH_IN";
      other_in.warehouse_id = warehouse_list.at(0).id;
      other_in.doc_date = kToday;
      other_in.partner = "备注：受赠样品";
      other_in.biz_category = "GIFT";
      other_in.lines.push_back(
          xiaotu::DocLineInput{.item_id = other.id, .qty = q(4), .price_cents = 250});
      const auto other_in_doc = documents.save_and_approve(other_in);
      check(other_in_doc.doc_no.rfind("QTRK", 0) == 0, "其他入库单号应以 QTRK 开头");
      check(documents.detail(other_in_doc.id).biz_category == "GIFT",
            "其他入库应保存业务类型");
      auto other_balance = f.balance_of(other.id);
      check(other_balance.qty == q(4) && other_balance.amount_cents == 1000,
            "其他入库应按录入单价入账");

      xiaotu::DocInput other_out;
      other_out.doc_type = "OTH_OUT";
      other_out.warehouse_id = warehouse_list.at(0).id;
      other_out.doc_date = kToday;
      other_out.partner = "备注：领用";
      other_out.biz_category = "USAGE";
      other_out.lines.push_back(
          xiaotu::DocLineInput{.item_id = other.id, .qty = q(1), .price_cents = 9999});
  return std::tuple{other, other_in, other_in_doc, other_balance, other_out};
}

auto stage_other_documents_part_2(MainFixture& f, SharedState& state, auto& other, auto& other_balance, auto& other_out) {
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
      const auto other_out_doc = documents.save_and_approve(other_out);
      check(other_out_doc.doc_no.rfind("QTCK", 0) == 0, "其他出库单号应以 QTCK 开头");
      check(documents.detail(other_out_doc.id).biz_category == "USAGE",
            "其他出库应保存业务类型");
      check(documents.list("OTH_IN").front().biz_category == "GIFT",
            "其他入库列表应返回业务类型");

      xiaotu::ReportFilter category_filter;
      category_filter.biz_category = "USAGE";
      const auto usage_ledger = reports.stock.stock_ledger(category_filter);
      check(usage_ledger.size() == 1 && usage_ledger.front().biz_category == "USAGE" &&
                usage_ledger.front().biz_type == "OTH_OUT",
            "库存流水应能按业务类型筛选");
      const auto usage_totals = reports.stock.stock_ledger_totals(category_filter);
      check(usage_totals.rows == 1 && usage_totals.qty == q(-1) &&
                usage_totals.amount_cents < 0,
            "库存流水合计应按全量计算且数量方向保持原样");

      xiaotu::ReportFilter other_filter;
      other_filter.from = kMonthStart;
      other_filter.to = kToday;
      other_filter.biz_category = "GIFT";
      const auto gift_summary = reports.stock.other_flow_summary(other_filter);
      check(gift_summary.size() == 1 && gift_summary[0].in_qty == q(4) &&
                gift_summary[0].in_amount_cents == 1000 && gift_summary[0].out_qty == 0,
            "其他出入库汇总应按业务类型归集赠品入库");
      other_filter.biz_category = "USAGE";
      const auto usage_summary = reports.stock.other_flow_summary(other_filter);
      check(usage_summary.size() == 1 && usage_summary[0].out_qty == q(1) &&
                usage_summary[0].out_amount_cents > 0,
            "其他出入库汇总应归集领用出库且出库金额取绝对值");
      other_balance = f.balance_of(other.id);
      check(other_balance.qty == q(3) && other_balance.amount_cents == 750,
            "其他出库应按移动加权平均结转成本，忽略录入单价");
      check(stock.ledger(other.id).size() == 2, "其他出入库应各写一条库存流水");
  return other_out_doc;
}

void stage_other_documents_part_3(MainFixture& f, SharedState& state, auto& other, auto& other_in, auto& other_in_doc, auto& other_out, auto& other_out_doc) {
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
      std::int64_t other_entries = 0;
      db.read([&](xiaotu::Conn& conn) {
        xiaotu::Stmt stmt(conn,
                          "SELECT COUNT(*) FROM ar_ap_entry WHERE doc_id IN (?, ?);");
        stmt.bind(1, other_in_doc.id).bind(2, other_out_doc.id);
        if (stmt.step()) other_entries = stmt.i64(0);
      });
      check(other_entries == 0, "其他出入库不应产生应收应付");

      bool other_out_rejected = false;
      try {
        xiaotu::DocInput overdraw;
        overdraw.doc_type = "OTH_OUT";
        overdraw.warehouse_id = warehouse_list.at(0).id;
        overdraw.doc_date = kToday;
        overdraw.lines.push_back(
            xiaotu::DocLineInput{.item_id = other.id, .qty = q(4), .price_cents = 0});
        documents.save_and_approve(overdraw);
      } catch (const xiaotu::AppError& error) {
        other_out_rejected = error.code() == "STOCK_INSUFFICIENT";
      }
      check(other_out_rejected, "其他出库库存不足应整单拒绝");
      check(f.balance_of(other.id).qty == q(3), "被拒绝的其他出库不应改变库存");

      // 业务类型方向限制：期初只入库、领用只出库；未选默认归入其他；非其他单据忽略。
      bool opening_out_rejected = false;
      try {
        xiaotu::DocInput invalid = other_out;
        invalid.biz_category = "OPENING";
        documents.save_and_approve(invalid);
      } catch (const xiaotu::AppError& error) {
        opening_out_rejected = error.code() == "INVALID_INPUT";
      }
      check(opening_out_rejected, "其他出库不允许期初业务类型");

      bool usage_in_rejected = false;
      try {
        xiaotu::DocInput invalid = other_in;
        invalid.biz_category = "USAGE";
        documents.save_and_approve(invalid);
      } catch (const xiaotu::AppError& error) {
        usage_in_rejected = error.code() == "INVALID_INPUT";
      }
      check(usage_in_rejected, "其他入库不允许领用业务类型");
}

void stage_other_documents_part_4(MainFixture& f, SharedState& state, auto& other, auto& other_out) {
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
      bool loss_out_allowed = false;
      try {
        xiaotu::DocInput invalid = other_out;
        invalid.biz_category = "LOSS";
        const auto loss_doc = documents.save_and_approve(invalid);
        loss_out_allowed = documents.detail(loss_doc.id).biz_category == "LOSS";
        documents.reverse(loss_doc.id);
      } catch (const xiaotu::AppError&) {
        loss_out_allowed = false;
      }
      check(loss_out_allowed, "其他出库应允许报损业务类型");
      check(f.balance_of(other.id).qty == q(3), "反审核报损后库存应回到 3 件");

      xiaotu::DocInput default_category;
      default_category.doc_type = "OTH_IN";
      default_category.warehouse_id = warehouse_list.at(0).id;
      default_category.doc_date = kToday;
      default_category.lines.push_back(
          xiaotu::DocLineInput{.item_id = other.id, .qty = q(1), .price_cents = 100});
      const auto default_draft = documents.save_draft(default_category);
      check(documents.detail(default_draft.id).biz_category == "OTHER",
            "其他入库未选业务类型时应归入其他");
      documents.delete_draft(default_draft.id);

      xiaotu::DocInput non_other_draft;
      non_other_draft.doc_type = "PUR_IN";
      non_other_draft.warehouse_id = warehouse_list.at(0).id;
      non_other_draft.doc_date = kToday;
      non_other_draft.biz_category = "LOSS";
      non_other_draft.lines.push_back(
          xiaotu::DocLineInput{.item_id = other.id, .qty = q(1), .price_cents = 100});
      const auto non_other_created = documents.save_draft(non_other_draft);
      check(documents.detail(non_other_created.id).biz_category.empty(),
            "非其他出入库单据应忽略业务类型");
      documents.delete_draft(non_other_created.id);
}

void stage_other_documents(MainFixture& f, SharedState& state) {
  auto [other, other_in, other_in_doc, other_balance, other_out] = stage_other_documents_part_1(f, state);
  auto other_out_doc = stage_other_documents_part_2(f, state, other, other_balance, other_out);
  stage_other_documents_part_3(f, state, other, other_in, other_in_doc, other_out, other_out_doc);
  stage_other_documents_part_4(f, state, other, other_out);
}

}  // namespace xiaotu::test_core
