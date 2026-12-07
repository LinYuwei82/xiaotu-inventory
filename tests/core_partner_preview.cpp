#include "core_stage.h"

namespace xiaotu::test_core {

void stage_partner_preview(MainFixture& f, SharedState& state) {
      auto& db = f.db;
      auto& suppliers = f.suppliers;
      auto& customers = f.customers;
      const auto& customer_key = state.customer_key;
      {
        // 归并预览（测试数据，不是真实业务数据）：同税号应命中高置信组，
        // 同名的 C:/S:/T: 三个 key 应单独列出。
        const auto preview_customer = customers.create(xiaotu::gen::CustomerRow{
            .code = "PREV-C1",
            .name = "预览测试甲",
            .phone = "138-0000-1111",
            .tax_no = "91330000TEST001"});
        const auto preview_supplier = suppliers.create(xiaotu::gen::SupplierRow{
            .code = "PREV-S1",
            .name = "预览测试甲",
            .phone = "13800001111",
            .tax_no = "9133-0000-TEST001"});
        const auto name_customer = customers.create(xiaotu::gen::CustomerRow{
            .code = "PREV-C2", .name = "预览同名乙", .phone = "13900000001"});
        const auto name_supplier = suppliers.create(xiaotu::gen::SupplierRow{
            .code = "PREV-S2", .name = "预览同名乙", .phone = "13900000002"});
        const std::string customer_key = "C:" + std::to_string(preview_customer.id);
        const std::string supplier_key = "S:" + std::to_string(preview_supplier.id);
        db.write([&](xiaotu::Conn& conn) {
          for (const auto& [key, direction, amount] :
               std::vector<std::tuple<std::string, int, std::int64_t>>{
                   {customer_key, 1, 1200}, {supplier_key, -1, 800}, {"T:预览测试甲", 1, 300}}) {
            xiaotu::Stmt stmt(conn,
                              "INSERT INTO ar_ap_entry (id, doc_id, doc_no, doc_type, direction,"
                              " partner_id, partner_name, partner_key, biz_date, due_date,"
                              " amount_cents, settled_cents, status, created_at, created_by)"
                              " VALUES (?, 0, '预览', 'OPENING_AR', ?, 0, '预览测试甲', ?, ?, '',"
                              " ?, 0, 'OPEN', ?, 'test');");
            stmt.bind(1, xiaotu::next_id())
                .bind(2, static_cast<std::int64_t>(direction))
                .bind(3, key)
                .bind(4, kToday)
                .bind(5, amount)
                .bind(6, kToday + " 00:00:00")
                .run();
          }
        });
        const auto preview = xiaotu::partner_merge_preview(db);
        check(preview.high_count == 1, "同税号客户/供应商应命中 1 组高置信");
        std::int64_t name_only_preview = 0;
        for (const auto& group : preview.groups) {
          if (group.match == xiaotu::PreviewMatch::NameOnly &&
              group.match_value == "预览同名乙") {
            ++name_only_preview;
          }
        }
        check(name_only_preview == 1, "仅同名一对应命中 1 组需人工确认");
        check(!preview.groups.empty() && preview.groups.front().keys_conflict,
              "跨客户/供应商的候选组应标记多个 partner_key");
        bool found_three_keys = false;
        for (const auto& unit : preview.multi_key_units) {
          if (unit.name == "预览测试甲" && unit.keys.size() == 3) found_three_keys = true;
        }
        check(found_three_keys, "同名 C:/S:/T: 三个 key 应列入多 key 清单");
        db.write([&](xiaotu::Conn& conn) {
          xiaotu::Stmt stmt(conn,
                            "DELETE FROM ar_ap_entry WHERE partner_key IN (?, ?, 'T:预览测试甲');");
          stmt.bind(1, customer_key).bind(2, supplier_key).run();
        });
        customers.remove(preview_customer.id);
        suppliers.remove(preview_supplier.id);
        customers.remove(name_customer.id);
        suppliers.remove(name_supplier.id);
      }
}

}  // namespace xiaotu::test_core
