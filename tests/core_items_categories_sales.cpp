#include "core_stage.h"

namespace xiaotu::test_core {

void stage_items_categories_sales_part_5(MainFixture& f, SharedState& state, auto& opening_doc, auto& created, auto& balances, auto& ledger, auto& listed);

auto stage_items_categories_sales_part_1(MainFixture& f, SharedState& state) {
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
      auto& item = state.item;
      auto& categorized = state.categorized;
      item = items.create(xiaotu::gen::ItemRow{.code = "T001", .name = "测试商品"});
      check(!item.code.empty(), "商品应创建成功");

      bool duplicate_rejected = false;
      try {
        items.create(xiaotu::gen::ItemRow{.code = "T001", .name = "重复编码"});
      } catch (const xiaotu::AppError& error) {
        duplicate_rejected = error.code() == "DUPLICATE_CODE";
      }
      check(duplicate_rejected, "重复编码应被拒绝");

      // 商品分类：三级路径、同级重名、按 path 取整棵子树、带商品时禁止删除。
      xiaotu::ItemCategoryService categories(db);
      const auto root = categories.create(0, "食品", 10, true);
      const auto child = categories.create(root.id, "饮料", 20, true);
      const auto grandchild = categories.create(child.id, "碳酸饮料", 30, true);
      check(root.path == "/" + std::to_string(root.id) + "/", "根分类 path 应以自身 id 结尾");
      check(grandchild.path == root.path + std::to_string(child.id) + "/" +
                                    std::to_string(grandchild.id) + "/",
            "子分类 path 应拼接父路径");
      check(grandchild.depth == 3, "第三层分类深度应为 3");
      bool sibling_duplicate = false;
      try {
        categories.create(root.id, "饮料", 0, true);
      } catch (const xiaotu::AppError& error) {
        sibling_duplicate = error.code() == "DUPLICATE_NAME";
      }
      check(sibling_duplicate, "同一级下重名分类应被拒绝");
  return std::tuple{categories, root, grandchild};
}

auto stage_items_categories_sales_part_2(MainFixture& f, SharedState& state, auto& categories, auto& root, auto& grandchild) {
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
      auto& item = state.item;
      auto& categorized = state.categorized;
      const auto subtree = categories.subtree_ids(root.id);
      check(subtree.size() == 3, "根分类子树应包含自身与两个下级");

      categorized = items.create(xiaotu::gen::ItemRow{.code = "C001",
                                                           .name = "可乐",
                                                           .barcode = "6901234567890",
                                                           .category_id = grandchild.id,
                                                           .tax_rate_bp = 1300});
      check(categorized.tax_rate_bp == 1300 && categorized.category_id == grandchild.id,
            "商品应保存分类与整数万分比税率");
      bool barcode_duplicate = false;
      try {
        items.create(xiaotu::gen::ItemRow{
            .code = "C002", .name = "重复条码商品", .barcode = "6901234567890"});
      } catch (const xiaotu::AppError& error) {
        barcode_duplicate = error.code() == "DUPLICATE_CODE";
      }
      check(barcode_duplicate, "重复条码应被拒绝");
      bool category_in_use = false;
      try {
        categories.remove(grandchild.id);
      } catch (const xiaotu::AppError& error) {
        category_in_use = error.code() == "CATEGORY_HAS_ITEMS";
      }
      check(category_in_use, "分类下还有商品时应拒绝删除");
      bool tax_out_of_range = false;
      try {
        items.create(xiaotu::gen::ItemRow{.code = "C003", .name = "错税率", .tax_rate_bp = 10001});
      } catch (const xiaotu::AppError& error) {
        tax_out_of_range = error.code() == "INVALID_INPUT";
      }
      check(tax_out_of_range, "税率超过 10000 个基点应被拒绝");

      // 库存不足：审核前整单校验，拒绝后不留下单据与流水。
      xiaotu::DocInput insufficient;
      insufficient.doc_type = "SAL_OUT";
      insufficient.warehouse_id = warehouse_list.at(0).id;
      insufficient.doc_date = kToday;
      insufficient.partner = "测试客户";
  return insufficient;
}

auto stage_items_categories_sales_part_3(MainFixture& f, SharedState& state, auto& insufficient) {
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
      auto& item = state.item;
      auto& categorized = state.categorized;
      insufficient.lines.push_back(
          xiaotu::DocLineInput{.item_id = item.id, .qty = q(5), .price_cents = 1000});
      bool insufficient_rejected = false;
      try {
        documents.save_and_approve(insufficient);
      } catch (const xiaotu::AppError& error) {
        insufficient_rejected = error.code() == "STOCK_INSUFFICIENT";
      }
      check(insufficient_rejected, "库存不足的出库应被拒绝");
      check(stock.balances().empty() && stock.ledger(item.id).empty() &&
                documents.list("SAL_OUT").empty(),
            "库存不足时不应写入任何单据或流水");

      xiaotu::DocInput opening;
      opening.doc_type = "PUR_IN";
      opening.warehouse_id = warehouse_list.at(0).id;
      opening.doc_date = kToday;
      opening.partner = "期初供应商";
      opening.lines.push_back(
          xiaotu::DocLineInput{.item_id = item.id, .qty = q(5), .price_cents = 1000});
      const auto opening_doc = documents.save_and_approve(opening);

      xiaotu::gen::EmployeeService employees(db);
      const auto person =
          employees.create(xiaotu::gen::EmployeeRow{.code = "E001", .name = "张三",
                                                    .phone = "13800000000"});
      check(person.id > 0, "应能创建职员档案");

      xiaotu::DocInput input;
      input.doc_type = "SAL_OUT";
      input.warehouse_id = warehouse_list.at(0).id;
      input.doc_date = kToday;
      input.partner = "测试客户";
      input.salesperson_id = person.id;
      input.lines.push_back(xiaotu::DocLineInput{.item_id = item.id, .qty = q(5), .price_cents = 1000});
  return std::tuple{opening_doc, person, input};
}

auto stage_items_categories_sales_part_4(MainFixture& f, SharedState& state, auto& person, auto& input) {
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
      auto& item = state.item;
      auto& categorized = state.categorized;
      const auto created = documents.save_and_approve(input);
      check(!created.doc_no.empty(), "应生成单据号");

      const auto created_detail = documents.detail(created.id);
      check(created_detail.salesperson_id == person.id &&
                created_detail.salesperson_name == "张三",
            "销售出库应保存业务员 id 与名称快照");

      xiaotu::DocInput unknown_person = input;
      unknown_person.salesperson_id = 999999;
      bool unknown_rejected = false;
      try {
        documents.save_draft(unknown_person);
      } catch (const xiaotu::AppError& error) {
        unknown_rejected = error.code() == "NOT_FOUND";
      }
      check(unknown_rejected, "不存在的业务员应被拒绝");

      // 非销售单据即使客户端传了业务员也应清空，避免污染报表维度。
      xiaotu::DocInput other_input = input;
      other_input.doc_type = "OTH_IN";
      other_input.biz_category = "OTHER";
      const auto other_draft = documents.save_draft(other_input);
      const auto other_detail = documents.detail(other_draft.id);
      check(other_detail.salesperson_id == 0 && other_detail.salesperson_name.empty(),
            "非销售单据不应保存业务员");

      const auto balances = stock.balances();
      check(balances.size() == 1, "应有一条库存余额");
      check(balances.at(0).qty == q(0), "出库 5 件后余额应为 0");

      const auto ledger = stock.ledger(item.id);
      check(ledger.size() == 2, "应有一条入库流水和一条出库流水");
      check(ledger.at(0).qty == q(-5), "出库流水数量应为 -5");

      const auto listed = documents.list("SAL_OUT");
  return std::tuple{created, balances, ledger, listed};
}

void stage_items_categories_sales_part_5(MainFixture& f, SharedState& state, auto& opening_doc, auto& created, auto& balances, auto& ledger, auto& listed) {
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
      auto& item = state.item;
      auto& categorized = state.categorized;
      check(listed.size() == 1 && listed.at(0).status == "APPROVED", "单据应为已审核状态");

      documents.reverse(created.id);
      const auto after_reverse = stock.balances();
      check(after_reverse.at(0).qty == q(5), "反审核后库存余额应回到 5");
      check(stock.ledger(item.id).size() == 3, "反审核应追加一条反向流水，而不是删除原流水");

      bool double_reverse_rejected = false;
      try {
        documents.reverse(created.id);
      } catch (const xiaotu::AppError& error) {
        double_reverse_rejected = error.code() == "INVALID_STATUS";
      }
      check(double_reverse_rejected, "重复反审核应被拒绝");

      documents.reverse(opening_doc.id);
      check(stock.balances().at(0).qty == q(0), "反审核期初入库后余额应回到 0");
}

void stage_items_categories_sales(MainFixture& f, SharedState& state) {
  auto [categories, root, grandchild] = stage_items_categories_sales_part_1(f, state);
  auto insufficient = stage_items_categories_sales_part_2(f, state, categories, root, grandchild);
  auto [opening_doc, person, input] = stage_items_categories_sales_part_3(f, state, insufficient);
  auto [created, balances, ledger, listed] = stage_items_categories_sales_part_4(f, state, person, input);
  stage_items_categories_sales_part_5(f, state, opening_doc, created, balances, ledger, listed);
}

}  // namespace xiaotu::test_core
