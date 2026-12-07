#include "core_stage.h"

namespace xiaotu::test_core {

void stage_cost_adjustment_part_2(MainFixture& f, SharedState& state, auto& adjust_item, auto& adjust_wh, auto& adjust_doc);
void stage_cost_adjustment_part_5(MainFixture& f, SharedState& state, auto& ledger_target);

auto stage_cost_adjustment_part_1(MainFixture& f, SharedState& state) {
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
      // 成本调整单：仓库与原因在明细行，只改结存金额；反审核不能把金额冲成负数。
      const auto adjust_item = items.create(
          xiaotu::gen::ItemRow{.code = "ADJ001", .name = "成本调整测试", .unit_id = 1});
      f.make_doc("PUR_IN", adjust_item.id, q(10), 1000);
      const std::int64_t adjust_wh = warehouse_list.at(0).id;

      xiaotu::DocInput adjust;
      adjust.doc_type = "CST_ADJ";
      adjust.doc_date = kToday;
      adjust.lines.push_back(xiaotu::DocLineInput{.item_id = adjust_item.id,
                                                  .qty = 0,
                                                  .price_cents = 0,
                                                  .warehouse_id = adjust_wh,
                                                  .adjust_cents = 500,
                                                  .adjust_reason = "运费分摊"});
      // 表头不传仓库（前端传 0），草稿也应取明细行仓库，不能撞 warehouse 外键。
      const auto adjust_draft_doc = documents.save_draft(adjust);
      check(documents.detail(adjust_draft_doc.id).warehouse_id == adjust_wh,
            "成本调整草稿的表头仓库应取明细行仓库");
      documents.delete_draft(adjust_draft_doc.id);
      const auto adjust_doc = documents.save_and_approve(adjust);
      check(adjust_doc.doc_no.rfind("CBTZ", 0) == 0, "成本调整单号应以 CBTZ 开头");
      auto adjust_balance = f.balance_of(adjust_item.id);
      check(adjust_balance.qty == q(10) && adjust_balance.amount_cents == 10500,
            "成本调整不应改变数量，只增加结存金额");
  return std::tuple{adjust_item, adjust_wh, adjust, adjust_doc};
}

void stage_cost_adjustment_part_2(MainFixture& f, SharedState& state, auto& adjust_item, auto& adjust_wh, auto& adjust_doc) {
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
      {
        // 数量为 0、只动金额的流水在收发明细与进销存汇总里单列「其他调整」。
        xiaotu::ReportFilter adjust_filter;
        adjust_filter.from = kMonthStart;
        adjust_filter.to = kToday;
        adjust_filter.item_id = adjust_item.id;
        const auto adjust_flows = reports.stock.goods_flow(adjust_filter);
        check(adjust_flows.size() == 1, "成本调整商品在收发明细中应有一行");
        check(adjust_flows.front().in_amount_cents == 10000 &&
                  adjust_flows.front().out_amount_cents == 0 &&
                  adjust_flows.front().adjust_amount_cents == 500,
              "成本调整 500 分应只落在「其他调整」，不并入收入 / 发出");
        const auto adjust_summary = reports.stock.inventory_summary(adjust_filter);
        check(adjust_summary.size() == 1 &&
                  adjust_summary.front().adjust_amount_cents == 500 &&
                  adjust_summary.front().closing_amount_cents == 10500,
              "进销存汇总期末金额应包含其他调整 500 分");
      }
      const auto adjust_detail = documents.detail(adjust_doc.id);
      check(adjust_detail.lines.at(0).warehouse_id == adjust_wh &&
                adjust_detail.lines.at(0).adjust_reason == "运费分摊",
            "成本调整单应逐行保存仓库与原因");
}

auto stage_cost_adjustment_part_3(MainFixture& f, SharedState& state, auto& adjust_item, auto& adjust_wh, auto& adjust, auto& adjust_doc) {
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
      {
        // 含税价：逐行算税再汇总，净额 + 税额 = 价税合计，整数分不差一。
        const auto tax_item = items.create(
            xiaotu::gen::ItemRow{.code = "TAX001", .name = "含税测试", .unit_id = 1});
        xiaotu::DocInput tax_doc;
        tax_doc.doc_type = "OTH_IN";
        tax_doc.warehouse_id = adjust_wh;
        tax_doc.doc_date = kToday;
        tax_doc.biz_category = "OTHER";
        tax_doc.lines.push_back(xiaotu::DocLineInput{.item_id = tax_item.id,
                                                     .qty = q(3),
                                                     .price_cents = 100,
                                                     .tax_rate_bp = 1300});
        tax_doc.lines.push_back(xiaotu::DocLineInput{.item_id = tax_item.id,
                                                     .qty = q(1),
                                                     .price_cents = 113,
                                                     .tax_rate_bp = 1300,
                                                     .price_includes_tax = true});
        const auto tax_created = documents.save_and_approve(tax_doc);
        const auto tax_detail = documents.detail(tax_created.id);
        check(tax_detail.lines.at(0).net_cents == 300 && tax_detail.lines.at(0).tax_cents == 39,
              "不含税单价 3.00 × 3 应按 13% 算出税额 0.39");
        check(tax_detail.lines.at(1).net_cents == 100 && tax_detail.lines.at(1).tax_cents == 13,
              "含税单价 1.13 应按 13% 反算出净额 1.00 / 税额 0.13");
        check(tax_detail.total_amount_cents == 413 && tax_detail.total_net_cents == 400 &&
                  tax_detail.total_tax_cents == 52 && tax_detail.total_with_tax_cents == 452,
              "单据合计应为金额 4.13 / 净额 4.00 / 税额 0.52 / 价税合计 4.52");
        check(tax_detail.lines.at(0).net_cents + tax_detail.lines.at(0).tax_cents == 339 &&
                  tax_detail.lines.at(1).net_cents + tax_detail.lines.at(1).tax_cents == 113,
              "每行净额 + 税额都应等于价税合计");
        documents.reverse(tax_created.id);
        items.remove(tax_item.id);
      }
      documents.reverse(adjust_doc.id);
      check(f.balance_of(adjust_item.id).amount_cents == 10000, "反审核成本调整应回退金额");

      bool negative_adjust_rejected = false;
      try {
        xiaotu::DocInput negative = adjust;
        negative.lines.at(0).adjust_cents = -10001;
        documents.save_and_approve(negative);
      } catch (const xiaotu::AppError& error) {
        negative_adjust_rejected = error.code() == "INVALID_INPUT";
      }
      check(negative_adjust_rejected, "调整后结存金额为负应被拒绝");

      const auto empty_item = items.create(
          xiaotu::gen::ItemRow{.code = "ADJ002", .name = "零库存商品", .unit_id = 1});
      bool zero_stock_rejected = false;
  return std::tuple{empty_item, zero_stock_rejected};
}

auto stage_cost_adjustment_part_4(MainFixture& f, SharedState& state, auto& adjust_item, auto& adjust, auto& empty_item, auto& zero_stock_rejected) {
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
        xiaotu::DocInput zero_adjust = adjust;
        zero_adjust.lines.at(0).item_id = empty_item.id;
        zero_adjust.lines.at(0).adjust_cents = 100;
        documents.save_and_approve(zero_adjust);
      } catch (const xiaotu::AppError& error) {
        zero_stock_rejected = error.code() == "INVALID_INPUT";
      }
      check(zero_stock_rejected, "零库存商品不允许留下结存金额");

      // 调整金额已被后续出库结转后，反审核调整单会让金额变负，必须拒绝。
      xiaotu::DocInput adjust_later = adjust;
      adjust_later.lines.at(0).adjust_cents = 1000;
      const auto adjust_later_doc = documents.save_and_approve(adjust_later);
      const auto consume_doc = f.make_doc("OTH_OUT", adjust_item.id, q(10), 0);
      bool cost_reverse_rejected = false;
      try {
        documents.reverse(adjust_later_doc.id);
      } catch (const xiaotu::AppError& error) {
        cost_reverse_rejected = error.code() == "REVERSE_WOULD_NEGATIVE";
      }
      check(cost_reverse_rejected, "反审核会使结存金额为负时应拒绝");
      documents.reverse(consume_doc.id);
      documents.reverse(adjust_later_doc.id);
      check(f.balance_of(adjust_item.id).amount_cents == 10000, "处理后续业务后可正常反审核");

      items.remove(adjust_item.id);
      items.remove(empty_item.id);

      check(xiaotu::find_print_target("DOC", "OTH_IN") != nullptr,
            "其他入库应登记为打印目标");
      check(xiaotu::find_print_target("DOC", "OTH_OUT") != nullptr,
            "其他出库应登记为打印目标");
      check(xiaotu::find_print_target("DOC", "SAL_ORDER") != nullptr,
            "销售订单应登记为打印目标");
      const auto* ledger_target = xiaotu::find_print_target("REPORT", "stock-ledger");
      check(ledger_target != nullptr && !ledger_target->columns.empty(),
            "库存流水明细应登记列白名单");
  return ledger_target;
}

void stage_cost_adjustment_part_5(MainFixture& f, SharedState& state, auto& ledger_target) {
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
      check(xiaotu::find_print_target("REPORT", "not-exist") == nullptr, "未知报表不应登记为目标");

      xiaotu::PrintTemplateService templates(db);
      const auto builtin = templates.resolve("REPORT", "stock-ledger");
      check(builtin.id == 0 && builtin.name.find("内置默认") != std::string::npos,
            "未配置模板时应回退到内置默认");
      check(xiaotu::resolved_print_columns(builtin).size() == ledger_target->columns.size(),
            "内置默认应显示全部登记列");
}

void stage_cost_adjustment(MainFixture& f, SharedState& state) {
  auto [adjust_item, adjust_wh, adjust, adjust_doc] = stage_cost_adjustment_part_1(f, state);
  stage_cost_adjustment_part_2(f, state, adjust_item, adjust_wh, adjust_doc);
  auto [empty_item, zero_stock_rejected] = stage_cost_adjustment_part_3(f, state, adjust_item, adjust_wh, adjust, adjust_doc);
  auto ledger_target = stage_cost_adjustment_part_4(f, state, adjust_item, adjust, empty_item, zero_stock_rejected);
  stage_cost_adjustment_part_5(f, state, ledger_target);
}

}  // namespace xiaotu::test_core
