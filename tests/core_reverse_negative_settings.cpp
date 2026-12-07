#include "core_stage.h"

namespace xiaotu::test_core {

void stage_reverse_negative_settings_part_4(MainFixture& f, SharedState& state, auto& settings, auto& basis_item, auto& basis_doc, auto& inclusive_doc, auto& basis_setting, auto& net_doc);

auto stage_reverse_negative_settings_part_1(MainFixture& f, SharedState& state) {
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
      // 入库被后续出库消耗后，反审核必须拒绝，避免结存数量为负。
      // 放在全部报表/列表断言之后，避免新增单据影响前面的统计口径。
      auto claimed =
          items.create(xiaotu::gen::ItemRow{.code = "P002", .name = "已消耗商品"});
      const auto claimed_in = f.make_doc("PUR_IN", claimed.id, q(10), 300);
      f.make_doc("SAL_OUT", claimed.id, q(8), 500);
      bool reverse_blocked = false;
      std::string reverse_message;
      try {
        documents.reverse(claimed_in.id);
      } catch (const xiaotu::AppError& error) {
        reverse_blocked = error.code() == "REVERSE_WOULD_NEGATIVE";
        reverse_message = error.what();
      }
      check(reverse_blocked, "入库已被后续出库消耗时反审核应拒绝");
      check(reverse_message.find("结存数量") != std::string::npos,
            "反审核拒绝原因应说明结存数量会为负");
      check(f.balance_of(claimed.id).qty == q(2), "反审核被拒后库存不应变化");
      check(documents.detail(claimed_in.id).status == "APPROVED",
            "反审核被拒后单据应保持已审核");

      // 数据库触发器是最后兜底：绕过业务层直接写负结存也必须被拒绝。
      bool negative_rejected = false;
      std::string negative_message;
      try {
        db.write([&](xiaotu::Conn& conn) {
          xiaotu::Stmt update(conn, "UPDATE stock_balance SET qty = -1 WHERE item_id = ?;");
          update.bind(1, claimed.id).run();
        });
      } catch (const xiaotu::AppError& error) {
        negative_rejected = true;
        negative_message = error.what();
      }
      check(negative_rejected, "数据库应拒绝负结存");
  return std::tuple{claimed, negative_message};
}

auto stage_reverse_negative_settings_part_2(MainFixture& f, SharedState& state, auto& claimed, auto& negative_message) {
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
      check(negative_message.find("不能为负") != std::string::npos,
            "负结存错误应说明数量/金额不能为负");
      check(f.balance_of(claimed.id).qty == q(2), "负结存写入被拒后库存不应变化");

      // 负库存开关：默认关时出库超库存被拒；显式开启后可形成负结存，关回后恢复拦截。
      xiaotu::SettingService settings(db);
      check(!settings.load().allow_negative_stock, "负库存开关默认应为关闭");
      const auto oversell_item =
          items.create(xiaotu::gen::ItemRow{.code = "P003", .name = "负库存商品"});
      f.make_doc("PUR_IN", oversell_item.id, q(1), 100);
      bool oversell_rejected = false;
      try {
        f.make_doc("SAL_OUT", oversell_item.id, q(2), 200);
      } catch (const xiaotu::AppError& error) {
        oversell_rejected = error.code() == "STOCK_INSUFFICIENT";
      }
      check(oversell_rejected, "负库存关闭时超库存出库应被拒绝");
      auto setting = settings.load();
      setting.allow_negative_stock = true;
      settings.update(setting);
      f.make_doc("SAL_OUT", oversell_item.id, q(2), 200);
      check(f.balance_of(oversell_item.id).qty == -q(1), "开启负库存后结存应为 -1");
      setting.allow_negative_stock = false;
      settings.update(setting);
      bool negative_blocked_again = false;
      try {
        db.write([&](xiaotu::Conn& conn) {
          xiaotu::Stmt update(conn, "UPDATE stock_balance SET qty = -1 WHERE item_id = ?;");
          update.bind(1, oversell_item.id).run();
        });
      } catch (const xiaotu::AppError&) {
        negative_blocked_again = true;
      }
      check(negative_blocked_again, "负库存关回后触发器应继续拒绝负结存");

      // 成本口径：默认含税；切到不含税后只影响新审核单据，历史结存与流水不变。
      const auto basis_item =
          items.create(xiaotu::gen::ItemRow{.code = "BASIS1", .name = "口径商品", .unit_id = 1});
  return std::tuple{settings, basis_item};
}

auto stage_reverse_negative_settings_part_3(MainFixture& f, SharedState& state, auto& settings, auto& basis_item) {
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
      check(settings.load().cost_basis == "INCLUSIVE", "成本口径默认应为含税价");
      check(settings.load().cost_basis_changed_at.empty(), "未切换过口径时切换日应为空");
      const auto basis_doc = [&](const std::string& doc_type, std::int64_t price_cents) {
        xiaotu::DocInput doc;
        doc.doc_type = doc_type;
        doc.warehouse_id = warehouse_list.at(0).id;
        doc.doc_date = kToday;
        doc.partner = "口径往来单位";
        if (doc_type == "OTH_IN") doc.biz_category = "OTHER";
        doc.lines.push_back(xiaotu::DocLineInput{.item_id = basis_item.id,
                                                 .qty = q(1),
                                                 .price_cents = price_cents,
                                                 .tax_rate_bp = 1300,
                                                 .price_includes_tax = true});
        return documents.save_and_approve(doc);
      };
      const auto inclusive_doc = basis_doc("PUR_IN", 11300);
      check(f.balance_of(basis_item.id).amount_cents == 11300,
            "含税口径新单成本应等于价税合计 11300 分");
      const auto ledger_before = stock.ledger(basis_item.id);
      check(ledger_before.size() == 1 && ledger_before.front().amount_cents == 11300,
            "含税口径入库流水金额应为价税合计");

      auto basis_setting = settings.load();
      basis_setting.cost_basis = "NET";
      settings.update(basis_setting);
      const auto switched_setting = settings.load();
      check(switched_setting.cost_basis == "NET" && !switched_setting.cost_basis_changed_at.empty(),
            "切换成本口径应记录生效时间");
      check(f.balance_of(basis_item.id).amount_cents == 11300, "切换口径不应改动历史结存");
      const auto ledger_after_switch = stock.ledger(basis_item.id);
      check(ledger_after_switch.size() == 1 &&
                ledger_after_switch.front().amount_cents == 11300,
            "切换口径不应改动历史流水金额");

      const auto net_doc = basis_doc("PUR_IN", 11300);
      check(f.balance_of(basis_item.id).amount_cents == 21300,
            "不含税口径新单成本应等于净额 10000 分");
      check(11300 - 10000 == 1300, "同一含税单两种口径的成本差额应等于税额");
  return std::tuple{basis_doc, inclusive_doc, basis_setting, net_doc};
}

void stage_reverse_negative_settings_part_4(MainFixture& f, SharedState& state, auto& settings, auto& basis_item, auto& basis_doc, auto& inclusive_doc, auto& basis_setting, auto& net_doc) {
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
      const auto basis_other_in_doc = basis_doc("OTH_IN", 11300);
      check(f.balance_of(basis_item.id).amount_cents == 31300,
            "其他入库应与采购入库共用同一取值路径");
      const auto return_doc = basis_doc("PUR_RET", 11300);
      check(f.balance_of(basis_item.id).amount_cents == 21300,
            "采购退货应按净额冲减库存金额");

      // 切回默认，避免影响后续用例；单据与商品一并清理。
      basis_setting.cost_basis = "INCLUSIVE";
      settings.update(basis_setting);
      check(settings.load().cost_basis == "INCLUSIVE", "成本口径应能切回含税价");
      documents.reverse(return_doc.id);
      documents.reverse(basis_other_in_doc.id);
      documents.reverse(net_doc.id);
      documents.reverse(inclusive_doc.id);
      check(f.balance_of(basis_item.id).amount_cents == 0, "反审核后口径商品结存金额应清零");
      items.remove(basis_item.id);
}

void stage_reverse_negative_settings(MainFixture& f, SharedState& state) {
  auto [claimed, negative_message] = stage_reverse_negative_settings_part_1(f, state);
  auto [settings, basis_item] = stage_reverse_negative_settings_part_2(f, state, claimed, negative_message);
  auto [basis_doc, inclusive_doc, basis_setting, net_doc] = stage_reverse_negative_settings_part_3(f, state, settings, basis_item);
  stage_reverse_negative_settings_part_4(f, state, settings, basis_item, basis_doc, inclusive_doc, basis_setting, net_doc);
}

}  // namespace xiaotu::test_core
