#include "core_partner_migration.h"

namespace xiaotu::test_core {

void stage_v28_partner_migration_part_1(V28Context& c);
void stage_v28_partner_migration_part_2(V28Context& c);
void stage_v28_partner_migration_part_3(V28Context& c);
void stage_v28_partner_migration_part_5(V28Context& c, std::int64_t& supplier_partner, std::int64_t& both_partner, std::string& cust_key, std::string& sup_key, std::string& cust_p_key, std::string& sup_p_key, std::string& both_p_key);
void stage_v28_partner_migration_part_9(V28Context& c, std::string& both_p_key, std::vector<xiaotu::AgingRow>& aging_all, bool& found_historical_settle);
void stage_v28_partner_migration_part_13(V28Context& c, std::int64_t& supplier_partner, std::string& sup_p_key, std::int64_t& sup_b_partner, xiaotu::PartnerMergeOutcome& sup_merged, std::vector<xiaotu::AgingRow>& sup_aging, std::int64_t& sup_target_total, bool& sup_source_split);
void stage_v28_partner_migration_part_17(V28Context& c, xiaotu::PartnerMergeOutcome& merged_again);

void stage_v28_partner_migration_part_1(V28Context& c) {
      auto& dir = c.dir;
      auto& mig = c.mig;
      auto& mig_customers = c.mig_customers;
      auto& mig_suppliers = c.mig_suppliers;
      auto& mig_reports = c.mig_reports;
      auto& mig_finance = c.mig_finance;
      auto& mig_settlements = c.mig_settlements;
      auto& cust_a = c.cust_a;
      auto& cust_b = c.cust_b;
      auto& sup_a = c.sup_a;
      auto& sup_b = c.sup_b;

      // v28 有数据情形：独立库先迁到 28，再回退成 v27，写入客户/供应商后走生产迁移路径。
        xiaotu::migrate(mig);
        mig.write_raw([&](xiaotu::Conn& conn) {
          bool rollback_ok = true;
          try {
            xiaotu::exec_sql(conn,
                           "DROP TABLE partner_merge_log;"
                           "DROP TABLE partner_legacy_map;"
                           "DROP TABLE partner;"
                           "DROP TABLE local_remember_token;"
                           "DROP INDEX IF EXISTS uk_doc_header_request;"
                           "ALTER TABLE doc_header DROP COLUMN request_id;"
                           "ALTER TABLE doc_header DROP COLUMN version;"
                           "ALTER TABLE doc_header DROP COLUMN remark;"
                           "ALTER TABLE app_user DROP COLUMN must_change_password;"
                           "ALTER TABLE app_user DROP COLUMN failed_count;"
                           "ALTER TABLE app_user DROP COLUMN locked_until;"
                           "ALTER TABLE doc_line DROP COLUMN batch_no;"
                           "ALTER TABLE doc_line DROP COLUMN expiry_date;"
                           "ALTER TABLE stock_ledger DROP COLUMN batch_no;"
                           "ALTER TABLE stock_ledger DROP COLUMN expiry_date;"
                           "DELETE FROM app_setting WHERE key IN"
                           " ('cost_basis', 'cost_basis_changed_at');"
                           "DELETE FROM schema_migration WHERE version >= 28;"
                           "PRAGMA user_version = 27;");
          } catch (...) {
            rollback_ok = false;
          }
          check(rollback_ok, "模拟库应能回退到 v27 结构");
        });
        check(mig.schema_version() == 27, "回退后模拟库应为 v27");

        cust_a = mig_customers.create(xiaotu::gen::CustomerRow{
            .code = "C001", .name = "迁移客户甲", .contact = "张三",
            .phone = "13800000001", .tax_no = "TAX-C001",
            .credit_limit_cents = 500000, .address = "甲地址"});
}

void stage_v28_partner_migration_part_2(V28Context& c) {
      auto& dir = c.dir;
      auto& mig = c.mig;
      auto& mig_customers = c.mig_customers;
      auto& mig_suppliers = c.mig_suppliers;
      auto& mig_reports = c.mig_reports;
      auto& mig_finance = c.mig_finance;
      auto& mig_settlements = c.mig_settlements;
      auto& cust_a = c.cust_a;
      auto& cust_b = c.cust_b;
      auto& sup_a = c.sup_a;
      auto& sup_b = c.sup_b;
        cust_b = mig_customers.create(
            xiaotu::gen::CustomerRow{.code = "C002", .name = "迁移客户乙"});
        sup_a = mig_suppliers.create(xiaotu::gen::SupplierRow{
            .code = "S001", .name = "迁移供应商甲", .phone = "13900000001",
            .tax_no = "TAX-S001"});
        // 与客户编码冲突，验证追加 -S{legacy_id} 后缀。
        sup_b = mig_suppliers.create(
            xiaotu::gen::SupplierRow{.code = "C001", .name = "迁移供应商乙"});

        mig.write([&](xiaotu::Conn& conn) {
          xiaotu::Stmt stmt(conn,
                            "INSERT INTO ar_ap_entry (id, doc_id, doc_no, doc_type, direction,"
                            " partner_id, partner_name, partner_key, biz_date, due_date,"
                            " amount_cents, settled_cents, status, created_at, created_by)"
                            " VALUES (?, 0, '迁移', 'OPENING_AR', 1, ?, '迁移客户甲', ?, ?, '',"
                            " 100, 0, 'OPEN', ?, 'test');");
          stmt.bind(1, xiaotu::next_id())
              .bind(2, cust_a.id)
              .bind(3, "C:" + std::to_string(cust_a.id))
              .bind(4, kToday)
              .bind(5, kToday + " 00:00:00")
              .run();
        });

        // 造数据阶段需要写审计，先用最新结构写完；随后回退审计列与 v35 预留列，模拟 v27 老库，
        // 这样迁移 v34 时历史审计行的来源 IP / 请求号会由默认值补成空串。
        mig.write_raw([&](xiaotu::Conn& conn) {
          bool rollback_ok = true;
          try {
            xiaotu::exec_sql(conn,
                             "ALTER TABLE audit_log DROP COLUMN client_ip;"
                             "ALTER TABLE audit_log DROP COLUMN request_id;");
          } catch (...) {
            rollback_ok = false;
          }
          check(rollback_ok, "模拟库应能回退审计来源两列");
        });

        xiaotu::migrate(mig);
        check(mig.schema_version() == 40, "有数据的模拟库应迁到 v40");
}

static void check_partner_counts(xiaotu::Conn& conn) {
  xiaotu::Stmt count(conn, "SELECT COUNT(*) FROM partner;");
  check(count.step() && count.i64(0) == 4, "4 条客户/供应商应 1:1 搬入 partner");

  // 迁移前的历史审计行不应被伪造来源，两列一律为空串。
  xiaotu::Stmt legacy(conn,
                      "SELECT COUNT(*) FROM audit_log"
                      " WHERE client_ip <> '' OR request_id <> '';");
  check(legacy.step() && legacy.i64(0) == 0,
        "历史审计行的来源 IP 与请求号应为空串");
}

static void check_migrated_customer(xiaotu::Conn& conn, V28Context& c) {
  auto& cust_a = c.cust_a;
  xiaotu::Stmt cust(conn,
                    "SELECT code, name, contact, phone, address, tax_no,"
                    " is_customer, is_supplier, credit_limit_cents, credit_days,"
                    " merged_into FROM partner WHERE id = ?;");
  cust.bind(1, cust_a.id);
  check(cust.step(), "客户应保留原 id 作为 partner.id");
  check(cust.text(0) == "C001" && cust.text(1) == "迁移客户甲" &&
            cust.text(2) == "张三" && cust.text(3) == "13800000001" &&
            cust.text(4) == "甲地址" && cust.text(5) == "TAX-C001",
        "客户字段应原样搬迁");
  check(cust.i64(6) == 1 && cust.i64(7) == 0 && cust.i64(8) == 500000 &&
            cust.i64(9) == 0 && cust.i64(10) == 0,
        "客户角色位、信用额度应正确，credit_days 与 merged_into 为 0");

  xiaotu::Stmt key(conn, "SELECT partner_key FROM ar_ap_entry WHERE doc_no = '迁移';");
  check(key.step() && key.text(0) == "C:" + std::to_string(cust_a.id),
        "本轮不改 partner_key，C: 键应保持原样");
}

static void check_migrated_supplier_and_maps(xiaotu::Conn& conn, V28Context& c) {
  auto& cust_a = c.cust_a;
  auto& cust_b = c.cust_b;
  auto& sup_a = c.sup_a;
  auto& sup_b = c.sup_b;
  const std::int64_t base = cust_a.id > cust_b.id ? cust_a.id : cust_b.id;
  xiaotu::Stmt sup(conn,
                   "SELECT id, code, is_customer, is_supplier, tax_no"
                   " FROM partner WHERE name = '迁移供应商甲';");
  check(sup.step(), "供应商应搬入 partner");
  check(sup.i64(0) == base + 1,
        "供应商新 id 应接在最大客户 id 之后按 supplier.id 递增");
  check(sup.text(1) == "S001" && sup.i64(2) == 0 && sup.i64(3) == 1 &&
            sup.text(4) == "TAX-S001",
        "供应商角色位、税号应正确");

  xiaotu::Stmt conflict(conn, "SELECT code FROM partner WHERE name = '迁移供应商乙';");
  check(conflict.step() && conflict.text(0) == "C001-S" + std::to_string(sup_b.id),
        "供应商编码与客户冲突时应追加 -S{legacy_id}");

  xiaotu::Stmt map(conn, "SELECT COUNT(*) FROM partner_legacy_map;");
  check(map.step() && map.i64(0) == 4, "映射表应覆盖客户与供应商各 2 条");
  xiaotu::Stmt sup_map(conn,
                       "SELECT partner_id FROM partner_legacy_map"
                       " WHERE side = 'supplier' AND legacy_id = ?;");
  sup_map.bind(1, sup_a.id);
  check(sup_map.step() && sup_map.i64(0) == base + 1,
        "映射表的供应商旧 id 应指向新 partner id");
  xiaotu::Stmt cust_map(conn,
                        "SELECT partner_id FROM partner_legacy_map"
                        " WHERE side = 'customer' AND legacy_id = ?;");
  cust_map.bind(1, cust_a.id);
  check(cust_map.step() && cust_map.i64(0) == cust_a.id,
        "映射表的客户旧 id 应与 partner id 相同");
}

static void check_migrated_partner_rows(V28Context& c) {
  auto& mig = c.mig;
  mig.read([&](xiaotu::Conn& conn) {
    check_partner_counts(conn);
    check_migrated_customer(conn, c);
    check_migrated_supplier_and_maps(conn, c);
  });
}

void stage_v28_partner_migration_part_3(V28Context& c) {
      auto& dir = c.dir;
      auto& mig = c.mig;
      auto& mig_customers = c.mig_customers;
      auto& mig_suppliers = c.mig_suppliers;
      auto& mig_reports = c.mig_reports;
      auto& mig_finance = c.mig_finance;
      auto& mig_settlements = c.mig_settlements;
      auto& cust_a = c.cust_a;
      auto& cust_b = c.cust_b;
      auto& sup_a = c.sup_a;
      auto& sup_b = c.sup_b;
        check_migrated_partner_rows(c);

        // 解析侧兼容 P: 键：老键行为不变，P: 按角色位 / 台账方向判定。
}


void stage_v28_partner_migration_part_5(V28Context& c, std::int64_t& supplier_partner, std::int64_t& both_partner, std::string& cust_key, std::string& sup_key, std::string& cust_p_key, std::string& sup_p_key, std::string& both_p_key) {
      auto& dir = c.dir;
      auto& mig = c.mig;
      auto& mig_customers = c.mig_customers;
      auto& mig_suppliers = c.mig_suppliers;
      auto& mig_reports = c.mig_reports;
      auto& mig_finance = c.mig_finance;
      auto& mig_settlements = c.mig_settlements;
      auto& cust_a = c.cust_a;
      auto& cust_b = c.cust_b;
      auto& sup_a = c.sup_a;
      auto& sup_b = c.sup_b;
        mig.write([&](xiaotu::Conn& conn) {
          xiaotu::Stmt both(conn,
                            "INSERT INTO partner (id, code, name, contact, phone, address,"
                            " tax_no, is_customer, is_supplier, credit_limit_cents, credit_days,"
                            " merged_into, status, is_deleted, created_at, created_by,"
                            " updated_at, updated_by) VALUES (?, 'BOTH', '兼买卖单位', '', '', '',"
                            " '', 1, 1, 0, 0, 0, 1, 0, '2026-11-01 09:00:00', 'test',"
                            " '2026-11-01 09:00:00', 'test');");
          both.bind(1, both_partner);
          both.run();
          const auto add_entry = [&](const std::string& key, int direction,
                                     std::int64_t amount, const std::string& name,
                                     std::int64_t partner_id = 0) {
            xiaotu::Stmt stmt(conn,
                              "INSERT INTO ar_ap_entry (id, doc_id, doc_no, doc_type, direction,"
                              " partner_id, partner_name, partner_key, biz_date, due_date,"
                              " amount_cents, settled_cents, status, created_at, created_by)"
                              " VALUES (?, 0, '解析', 'OPENING_AR', ?, ?, ?, ?, ?, '', ?, 0,"
                              " 'OPEN', ?, 'test');");
            stmt.bind(1, xiaotu::next_id())
                .bind(2, static_cast<std::int64_t>(direction))
                .bind(3, partner_id)
                .bind(4, name)
                .bind(5, key)
                .bind(6, kToday)
                .bind(7, amount)
                .bind(8, kToday + " 00:00:00")
                .run();
          };
          add_entry(cust_key, 1, 300, "老客户应收", cust_a.id);
          add_entry(sup_key, -1, 200, "老供应商应付", sup_a.id);
          add_entry("T:老文本单位", 1, 100, "老文本单位");
          add_entry(cust_p_key, 1, 1000, "迁移客户甲", cust_a.id);
          add_entry(sup_p_key, -1, 800, "迁移供应商甲", supplier_partner);
          add_entry(both_p_key, -1, 500, "兼买卖单位", both_partner);
        });
}



}  // namespace xiaotu::test_core
