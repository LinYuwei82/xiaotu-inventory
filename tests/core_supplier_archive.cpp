#include "core_stage.h"

namespace xiaotu::test_core {

void stage_supplier_archive_part_3(MainFixture& f, SharedState& state, auto& missing_supplier_rejected);

auto stage_supplier_archive_part_1(MainFixture& f, SharedState& state) {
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
      auto& supplier_item = state.supplier_item;
      auto& supplier = state.supplier;
      // 供应商档案：CRUD、编码唯一，并能被采购单据引用。
      supplier = suppliers.create(
          xiaotu::gen::SupplierRow{.code = "GYS001", .name = "测试供应商", .contact = "张三"});
      check(supplier.id > 0 && supplier.name == "测试供应商", "供应商应创建成功");
      bool duplicate_supplier_rejected = false;
      try {
        suppliers.create(xiaotu::gen::SupplierRow{.code = "GYS001", .name = "重复供应商"});
      } catch (const xiaotu::AppError& error) {
        duplicate_supplier_rejected = error.code() == "DUPLICATE_CODE";
      }
      check(duplicate_supplier_rejected, "重复供应商编码应被拒绝");

      supplier_item =
          items.create(xiaotu::gen::ItemRow{.code = "G001", .name = "供应商商品"});
      xiaotu::DocInput supplier_doc;
      supplier_doc.doc_type = "PUR_IN";
      supplier_doc.warehouse_id = warehouse_list.at(0).id;
      supplier_doc.doc_date = kToday;
      supplier_doc.partner_id = supplier.id;
      supplier_doc.partner = "手工填写的名称应被档案覆盖";
      supplier_doc.lines.push_back(
          xiaotu::DocLineInput{.item_id = supplier_item.id, .qty = q(2), .price_cents = 500});
      const auto supplier_doc_created = documents.save_and_approve(supplier_doc);
      const auto supplier_doc_detail = documents.detail(supplier_doc_created.id);
      check(supplier_doc_detail.partner_id == supplier.id, "采购单据应记录供应商 id");
      check(supplier_doc_detail.partner == "测试供应商", "单据往来单位应取供应商档案名称");
  return supplier_doc_created;
}

auto stage_supplier_archive_part_2(MainFixture& f, SharedState& state, auto& supplier_doc_created) {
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
      auto& supplier_item = state.supplier_item;
      auto& supplier = state.supplier;
      db.read([&](xiaotu::Conn& conn) {
        xiaotu::Stmt key(conn, "SELECT partner_key FROM ar_ap_entry WHERE doc_id = ?;");
        key.bind(1, supplier_doc_created.id);
        check(key.step(), "采购审核后应生成应付记录");
        const std::int64_t partner_id = xiaotu::find_partner_for_archive(
            conn, xiaotu::PartnerSide::Supplier, supplier.id);
        check(partner_id > 0, "新供应商首次写入应补建 partner 与映射");
        check(key.text(0) == "P:" + std::to_string(partner_id),
              "采购应付键应写作 P:{partner_id}");
      });

      // 同一新供应商被第二张单据引用：只复用同一条 partner 与映射，审核不失败。
      xiaotu::DocInput supplier_doc2;
      supplier_doc2.doc_type = "PUR_IN";
      supplier_doc2.warehouse_id = warehouse_list.at(0).id;
      supplier_doc2.doc_date = kToday;
      supplier_doc2.partner_id = supplier.id;
      supplier_doc2.lines.push_back(
          xiaotu::DocLineInput{.item_id = supplier_item.id, .qty = q(1), .price_cents = 500});
      const auto supplier_doc2_created = documents.save_and_approve(supplier_doc2);
      check(supplier_doc2_created.id > 0, "同一供应商的第二张单据应审核成功");
      db.read([&](xiaotu::Conn& conn) {
        xiaotu::Stmt map(conn,
                         "SELECT COUNT(*), MIN(partner_id) FROM partner_legacy_map"
                         " WHERE side = 'supplier' AND legacy_id = ?;");
        map.bind(1, supplier.id);
        check(map.step() && map.i64(0) == 1, "同一供应商只应有一条 legacy 映射");
        const std::int64_t partner_id = map.i64(1);
        xiaotu::Stmt origin(conn, "SELECT origin FROM partner WHERE id = ?;");
        origin.bind(1, partner_id);
        check(origin.step() && origin.text(0) == "AUTO_ARCHIVE",
              "自动补建的 partner 应标记 AUTO_ARCHIVE");
        xiaotu::Stmt keys(conn,
                          "SELECT DISTINCT partner_key FROM ar_ap_entry"
                          " WHERE doc_id IN (?, ?);");
        keys.bind(1, supplier_doc_created.id).bind(2, supplier_doc2_created.id);
        int rows = 0;
        while (keys.step()) {
          ++rows;
          check(keys.text(0) == "P:" + std::to_string(partner_id),
                "两张单据应复用同一 P: 键");
        }
        check(rows == 1, "两张单据的应付记录应指向同一个 partner");
      });

      bool missing_supplier_rejected = false;
  return missing_supplier_rejected;
}

void stage_supplier_archive_part_3(MainFixture& f, SharedState& state, auto& missing_supplier_rejected) {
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
      auto& supplier_item = state.supplier_item;
      auto& supplier = state.supplier;
      try {
        xiaotu::DocInput bad;
        bad.doc_type = "PUR_IN";
        bad.warehouse_id = warehouse_list.at(0).id;
        bad.doc_date = kToday;
        bad.partner_id = 999999;
        bad.lines.push_back(
            xiaotu::DocLineInput{.item_id = supplier_item.id, .qty = q(1), .price_cents = 100});
        documents.save_and_approve(bad);
      } catch (const xiaotu::AppError& error) {
        missing_supplier_rejected = error.code() == "NOT_FOUND";
      }
      check(missing_supplier_rejected, "引用不存在的供应商应被拒绝");

      // 采购单据必须填供应商：草稿可暂不填，审核时拒绝。
      {
        xiaotu::DocInput no_supplier_draft;
        no_supplier_draft.doc_type = "PUR_IN";
        no_supplier_draft.warehouse_id = warehouse_list.at(0).id;
        no_supplier_draft.doc_date = kToday;
        no_supplier_draft.lines.push_back(
            xiaotu::DocLineInput{.item_id = supplier_item.id, .qty = q(1), .price_cents = 100});
        const auto created_draft = documents.save_draft(no_supplier_draft);
        bool approve_rejected = false;
        try {
          documents.approve(created_draft.id);
        } catch (const xiaotu::AppError& error) {
          approve_rejected =
              error.code() == "INVALID_INPUT" && error.what() == std::string("采购单据必须选择供应商");
        }
        check(approve_rejected, "草稿未选供应商时审核应被拒绝");
        documents.delete_draft(created_draft.id);
      }
}

void stage_supplier_archive(MainFixture& f, SharedState& state) {
  auto supplier_doc_created = stage_supplier_archive_part_1(f, state);
  auto missing_supplier_rejected = stage_supplier_archive_part_2(f, state, supplier_doc_created);
  stage_supplier_archive_part_3(f, state, missing_supplier_rejected);
}

}  // namespace xiaotu::test_core
