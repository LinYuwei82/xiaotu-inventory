#include "core_partner_migration.h"

namespace xiaotu::test_core {

void stage_v28_partner_migration_part_1(V28Context& c);
void stage_v28_partner_migration_part_2(V28Context& c);
void stage_v28_partner_migration_part_3(V28Context& c);
void stage_v28_partner_migration_part_5(V28Context& c, std::int64_t& supplier_partner, std::int64_t& both_partner, std::string& cust_key, std::string& sup_key, std::string& cust_p_key, std::string& sup_p_key, std::string& both_p_key);
void stage_v28_partner_migration_part_9(V28Context& c, std::string& both_p_key, std::vector<xiaotu::AgingRow>& aging_all, bool& found_historical_settle);
void stage_v28_partner_migration_part_13(V28Context& c, std::int64_t& supplier_partner, std::string& sup_p_key, std::int64_t& sup_b_partner, xiaotu::PartnerMergeOutcome& sup_merged, std::vector<xiaotu::AgingRow>& sup_aging, std::int64_t& sup_target_total, bool& sup_source_split);
void stage_v28_partner_migration_part_17(V28Context& c, xiaotu::PartnerMergeOutcome& merged_again);

auto stage_v28_partner_migration_part_6(V28Context& c, auto& cust_key, auto& sup_key, auto& cust_p_key, auto& sup_p_key, auto& both_p_key) {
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
        mig.read([&](xiaotu::Conn& conn) {
          check(xiaotu::partner_key_direction(conn, cust_key) == 1,
                "C: 键老数据仍判应收");
          check(xiaotu::partner_key_direction(conn, sup_key) == -1,
                "S: 键老数据仍判应付");
          check(xiaotu::partner_key_direction(conn, "T:老文本单位") == 1,
                "T: 键老数据仍判应收");
          check(xiaotu::partner_key_direction(conn, cust_p_key) == 1,
                "P: 客户档案应判应收");
          check(xiaotu::partner_key_direction(conn, sup_p_key) == -1,
                "P: 供应商档案应判应付");
          check(xiaotu::partner_key_direction(conn, both_p_key) == -1,
                "兼买卖单位台账只有应付时应按台账判应付");
          check(xiaotu::partner_key_name(conn, cust_p_key) == "迁移客户甲" &&
                    xiaotu::partner_key_name(conn, sup_p_key) == "迁移供应商甲",
                "P: 键应能解析出 partner 名称");
          check(xiaotu::partner_key_name(conn, "P:99999999").empty(),
                "不存在的 partner 不应命中档案");
        });

        // 账龄：P: 键按台账方向归集，且不影响 C:/S:/T: 的旧口径。
        const auto aging_all = mig_reports.finance.ar_ap_aging(0, kToday);
        bool aging_p_ar = false, aging_p_ap = false, aging_c_split = false;
        for (const auto& row : aging_all) {
          if (row.partner_key == cust_p_key && row.direction == 1 &&
              row.total_cents == 1400) {
            aging_p_ar = true;
          }
          if (row.partner_key == sup_p_key && row.direction == -1 &&
              row.total_cents == 1000) {
            aging_p_ap = true;
          }
          if (row.partner_key == cust_key) aging_c_split = true;
        }
        check(aging_p_ar && aging_p_ap,
              "账龄应把历史 C: 与新 P: 合成一行，金额相加正确");
        check(!aging_c_split, "同一单位不应再出现独立的 C: 行");
        const auto aging_ap_only = mig_reports.finance.ar_ap_aging(-1, kToday);
  return std::tuple{aging_all, aging_ap_only};
}


auto stage_v28_partner_migration_part_7(V28Context& c, auto& cust_p_key, auto& sup_p_key, auto& both_p_key, auto& aging_ap_only) {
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
        bool ap_only_ok = !aging_ap_only.empty();
        for (const auto& row : aging_ap_only) {
          if (row.direction != -1) ap_only_ok = false;
        }
        check(ap_only_ok, "账龄按应付筛选时应只返回 direction=-1 的行");

        // 对账单：P: 键应从 partner 解析名称，历史 C: 与新 P: 合并取数。
        const auto statement = mig_reports.finance.partner_statement(cust_p_key, 1, "", "");
        check(statement.partner_name == "迁移客户甲",
              "P: 对账单应从 partner 解析名称，而不是落到无档案");
        check(statement.increase_cents == 1400,
              "P: 对账单应收发生额应合并历史 C: 与新 P: 记录");

        // 核销：P: 键在应收/应付记录里要能解析出档案名称。
        const auto finance_p = mig_finance.entries(0, both_p_key, "");
        check(finance_p.size() == 1 && finance_p.front().direction == -1,
              "台账按 P: 键筛选应返回该单位的应付记录");

        xiaotu::SettlementCreateInput settle_input;
        settle_input.direction = -1;
        settle_input.partner_key = sup_p_key;
        settle_input.amount_cents = 100;
        settle_input.account_id = 1;
        settle_input.method = "CASH";
        settle_input.operator_name = "test";
        const auto settlement = mig_settlements.create(settle_input);
  return settlement;
}


auto stage_v28_partner_migration_part_4(V28Context& c) {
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
        const std::int64_t customer_max = cust_a.id > cust_b.id ? cust_a.id : cust_b.id;
        const std::int64_t supplier_partner = customer_max + 1;  // 供应商甲的新 partner id
        const std::int64_t both_partner = customer_max + 5000;
        const std::string cust_key = "C:" + std::to_string(cust_a.id);
        const std::string sup_key = "S:" + std::to_string(sup_a.id);
        const std::string cust_p_key = "P:" + std::to_string(cust_a.id);
        const std::string sup_p_key = "P:" + std::to_string(supplier_partner);
        const std::string both_p_key = "P:" + std::to_string(both_partner);
  return std::tuple{customer_max, supplier_partner, both_partner, cust_key, sup_key, cust_p_key, sup_p_key, both_p_key};
}


auto stage_v28_partner_migration_part_8(V28Context& c, auto& cust_key, auto& cust_p_key, auto& settlement) {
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
        check(settlement.partner_name == "迁移供应商甲",
              "核销 P: 键时应从 partner 解析往来单位名称");

        // 欠款 Top N：同一单位的历史 C: 与新 P: 应合成一行。
        const auto dashboard = mig_reports.dashboard.dashboard(kToday);
        int debtor_rows = 0;
        std::int64_t debtor_cents = 0;
        for (const auto& debtor : dashboard.top_debtors) {
          if (debtor.partner_id == cust_a.id) {
            ++debtor_rows;
            debtor_cents = debtor.outstanding_cents;
          }
        }
        check(debtor_rows == 1 && debtor_cents == 1400,
              "欠款 Top N 应把同一单位的 C:/P: 合并为一行且金额相加正确");

        // 收付款明细：按 P: 过滤应能看到该单位历史 C: 的收付款。
        xiaotu::SettlementCreateInput prepay;
        prepay.direction = 1;
        prepay.partner_key = cust_key;
        prepay.amount_cents = 50;
        prepay.account_id = 1;
        prepay.method = "CASH";
        prepay.operator_name = "test";
        mig_settlements.create(prepay);
        bool found_historical_settle = false;
        for (const auto& row : mig_settlements.list(1, cust_p_key)) {
          if (row.partner_key == cust_key && row.amount_cents == 50) {
            found_historical_settle = true;
          }
        }
  return found_historical_settle;
}


auto stage_v28_partner_migration_part_10(V28Context& c, auto& customer_max) {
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
        mig.read([&](xiaotu::Conn& conn) {
          xiaotu::Stmt origins(conn, "SELECT COUNT(*) FROM partner WHERE origin <> 'MANUAL';");
          check(origins.step() && origins.i64(0) == 0, "历史迁移记录应默认为 MANUAL");
        });
        const auto auto_customer = mig_customers.create(
            xiaotu::gen::CustomerRow{.code = "SRC-A", .name = "来源标记单位"});
        std::int64_t auto_partner = 0;
        mig.write([&](xiaotu::Conn& conn) {
          auto_partner = xiaotu::ensure_partner_for_archive(
              conn, xiaotu::PartnerSide::Customer, auto_customer.id);
          check(auto_partner == auto_customer.id, "自动补建客户应沿用档案 id");
        });
        mig.read([&](xiaotu::Conn& conn) {
          xiaotu::Stmt origin(conn, "SELECT origin FROM partner WHERE id = ?;");
          origin.bind(1, auto_partner);
          check(origin.step() && origin.text(0) == "AUTO_ARCHIVE",
                "首次引用补建的 partner 应标记 AUTO_ARCHIVE");
        });

        const std::int64_t manual_partner =
            (customer_max > auto_customer.id ? customer_max : auto_customer.id) + 9000;
  return manual_partner;
}


auto stage_v28_partner_migration_part_11(V28Context& c, auto& manual_partner) {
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
          // 手工创建的 partner 不写 origin，走默认 MANUAL。
          xiaotu::Stmt partner(conn,
                               "INSERT INTO partner (id, code, name, contact, phone, address,"
                               " tax_no, is_customer, is_supplier, credit_limit_cents,"
                               " credit_days, merged_into, status, is_deleted, created_at,"
                               " created_by, updated_at, updated_by) VALUES (?, 'SRC-M',"
                               " '来源标记单位', '', '', '', '', 1, 0, 0, 0, 0, 1, 0,"
                               " '2026-11-01 09:00:00', 'test', '2026-11-01 09:00:00', 'test');");
          partner.bind(1, manual_partner);
          partner.run();
          xiaotu::Stmt ledger(conn,
                              "INSERT INTO ar_ap_entry (id, doc_id, doc_no, doc_type, direction,"
                              " partner_id, partner_name, partner_key, biz_date, due_date,"
                              " amount_cents, settled_cents, status, created_at, created_by)"
                              " VALUES (?, 0, '来源', 'OPENING_AR', 1, ?, '来源标记单位', ?, ?, '',"
                              " 77, 0, 'OPEN', ?, 'test');");
          ledger.bind(1, xiaotu::next_id())
              .bind(2, manual_partner)
              .bind(3, "P:" + std::to_string(manual_partner))
              .bind(4, kToday)
              .bind(5, kToday + " 00:00:00")
              .run();
        });
        const auto origin_preview = xiaotu::partner_merge_preview(mig);
        bool saw_auto = false, saw_manual = false;
        for (const auto& group : origin_preview.groups) {
          for (const auto& row : group.rows) {
            if (row.origin == "AUTO_ARCHIVE") saw_auto = true;
            if (row.origin == "MANUAL") saw_manual = true;
          }
        }
        check(saw_auto && saw_manual, "归并预览应能区分自动补建与手工记录");
        const std::string origin_text = xiaotu::partner_preview_text(origin_preview);
        check(origin_text.find("自动补建") != std::string::npos &&
                  origin_text.find("手工/合并") != std::string::npos,
              "预览文本应显示来源标记");
        const std::string origin_json = xiaotu::partner_preview_json(origin_preview);
  return origin_json;
}


auto stage_v28_partner_migration_part_12(V28Context& c, auto& supplier_partner, auto& origin_json) {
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
        check(origin_json.find("\"origin\":\"AUTO_ARCHIVE\"") != std::string::npos &&
                  origin_json.find("\"origin\":\"MANUAL\"") != std::string::npos,
              "预览 JSON 应输出来源标记");

        // 供应商合并：沿用 partner_legacy_map 的 S: 历史键，合并后账龄归到保留档案。
        std::int64_t sup_b_partner = 0;
        mig.read([&](xiaotu::Conn& conn) {
          xiaotu::Stmt stmt(conn,
                            "SELECT partner_id FROM partner_legacy_map"
                            " WHERE side = 'supplier' AND legacy_id = ?;");
          stmt.bind(1, sup_b.id);
          if (stmt.step()) sup_b_partner = stmt.i64(0);
        });
        check(sup_b_partner > 0, "供应商乙应有 partner 映射");
        mig.write([&](xiaotu::Conn& conn) {
          xiaotu::Stmt stmt(conn,
                            "INSERT INTO ar_ap_entry (id, doc_id, doc_no, doc_type, direction,"
                            " partner_id, partner_name, partner_key, biz_date, due_date,"
                            " amount_cents, settled_cents, status, created_at, created_by)"
                            " VALUES (?, 0, '供应商合并前', 'OPENING_AP', -1, ?, '迁移供应商乙',"
                            " ?, ?, '', 300, 0, 'OPEN', ?, 'test');");
          stmt.bind(1, xiaotu::next_id())
              .bind(2, sup_b.id)
              .bind(3, "S:" + std::to_string(sup_b.id))
              .bind(4, kToday)
              .bind(5, kToday + " 00:00:00")
              .run();
        });
        const auto sup_merged =
            xiaotu::partner_merge(mig, supplier_partner, {sup_b_partner}, "test");
        check(sup_merged.target_id == supplier_partner, "供应商合并应保留指定档案");
        const auto sup_aging = mig_reports.finance.ar_ap_aging(-1, kToday);
        std::int64_t sup_target_total = 0;
        bool sup_source_split = false;
  return std::tuple{sup_b_partner, sup_merged, sup_aging, sup_target_total, sup_source_split};
}


auto stage_v28_partner_migration_part_14(V28Context& c) {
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
          xiaotu::Stmt stmt(conn,
                            "INSERT INTO ar_ap_entry (id, doc_id, doc_no, doc_type, direction,"
                            " partner_id, partner_name, partner_key, biz_date, due_date,"
                            " amount_cents, settled_cents, status, created_at, created_by)"
                            " VALUES (?, 0, '合并前', 'OPENING_AR', 1, ?, '迁移客户乙', ?, ?, '',"
                            " 600, 0, 'OPEN', ?, 'test');");
          stmt.bind(1, xiaotu::next_id())
              .bind(2, cust_b.id)
              .bind(3, "C:" + std::to_string(cust_b.id))
              .bind(4, kToday)
              .bind(5, kToday + " 00:00:00")
              .run();
        });
        const auto aging_before_merge = mig_reports.finance.ar_ap_aging(0, kToday);
        std::int64_t before_target = 0;
        std::int64_t before_source = 0;
        for (const auto& row : aging_before_merge) {
          if (row.partner_key == "P:" + std::to_string(cust_a.id)) before_target = row.total_cents;
          if (row.partner_key == "P:" + std::to_string(cust_b.id)) before_source = row.total_cents;
        }
        check(before_target == 1400 && before_source == 600,
              "合并前两条档案应各有一行账龄");

        const auto merged = xiaotu::partner_merge(
            mig, cust_a.id, {static_cast<std::int64_t>(cust_b.id)}, "test");
        check(merged.log_id > 0 && merged.target_id == cust_a.id,
              "合并应写入日志并返回保留档案");
  return merged;
}


auto stage_v28_partner_migration_part_15(V28Context& c, auto& merged) {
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
        mig.read([&](xiaotu::Conn& conn) {
          xiaotu::Stmt source(conn, "SELECT merged_into FROM partner WHERE id = ?;");
          source.bind(1, cust_b.id);
          check(source.step() && source.i64(0) == cust_a.id,
                "被合并档案的 merged_into 应指向保留档案");
          xiaotu::Stmt audit(conn,
                             "SELECT COUNT(*) FROM audit_log WHERE action = 'partner_merge'"
                             " AND entity_id = ?;");
          audit.bind(1, cust_a.id);
          check(audit.step() && audit.i64(0) == 1, "合并动作应写审计日志");
          xiaotu::Stmt log(conn,
                           "SELECT target_snapshot, sources_snapshot, source_keys, moved_maps"
                           " FROM partner_merge_log WHERE id = ?;");
          log.bind(1, merged.log_id);
          check(log.step() && log.text(0).find("\"id\"") != std::string::npos &&
                    log.text(1).find(std::to_string(cust_b.id)) != std::string::npos &&
                    log.text(2).find("\"C:" + std::to_string(cust_b.id)) != std::string::npos,
                "合并日志应保存前后快照与源档案历史键");
        });

        const auto aging_merged = mig_reports.finance.ar_ap_aging(0, kToday);
        bool merged_single_row = false;
        bool merged_source_split = false;
        for (const auto& row : aging_merged) {
          if (row.partner_key == "P:" + std::to_string(cust_a.id) &&
              row.total_cents == 2000) {
            merged_single_row = true;
          }
          if (row.partner_key == "P:" + std::to_string(cust_b.id) ||
              row.partner_key == "C:" + std::to_string(cust_b.id)) {
            merged_source_split = true;
          }
        }
        check(merged_single_row && !merged_source_split,
              "合并后账龄应只剩保留档案一行，金额为两条之和");
        const auto merged_statement = mig_reports.finance.partner_statement(
            "P:" + std::to_string(cust_a.id), 1, "", "");
  return merged_statement;
}


auto stage_v28_partner_migration_part_16(V28Context& c, auto& merged, auto& merged_statement) {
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
        check(merged_statement.partner_name == "迁移客户甲" &&
                  merged_statement.increase_cents == 2000,
              "合并后对账单应使用保留档案名称并合并发生额");

        // 撤销：没有新业务写入，完整回到合并前两条档案。
        xiaotu::partner_merge_undo(mig, merged.log_id, "test");
        mig.read([&](xiaotu::Conn& conn) {
          xiaotu::Stmt target(conn, "SELECT merged_into FROM partner WHERE id = ?;");
          target.bind(1, cust_a.id);
          check(target.step() && target.i64(0) == 0, "撤销后保留档案 merged_into 应清零");
          xiaotu::Stmt source(conn, "SELECT merged_into FROM partner WHERE id = ?;");
          source.bind(1, cust_b.id);
          check(source.step() && source.i64(0) == 0, "撤销后被合并档案应恢复独立");
          xiaotu::Stmt audit(conn,
                             "SELECT COUNT(*) FROM audit_log"
                             " WHERE action = 'partner_merge_undo' AND entity_id = ?;");
          audit.bind(1, cust_a.id);
          check(audit.step() && audit.i64(0) == 1, "撤销动作应写审计日志");
        });
        const auto aging_undone = mig_reports.finance.ar_ap_aging(0, kToday);
        std::int64_t undone_target = 0;
        std::int64_t undone_source = 0;
        for (const auto& row : aging_undone) {
          if (row.partner_key == "P:" + std::to_string(cust_a.id)) undone_target = row.total_cents;
          if (row.partner_key == "P:" + std::to_string(cust_b.id)) undone_source = row.total_cents;
        }
        check(undone_target == 1400 && undone_source == 600,
              "撤销后账龄应回到合并前两条档案");

        // 合并后新写业务：撤销被拒绝且不做半截撤销。
        const auto merged_again = xiaotu::partner_merge(
            mig, cust_a.id, {static_cast<std::int64_t>(cust_b.id)}, "test");
  return merged_again;
}


void stage_v28_partner_migration(const fs::path& dir) {
  V28Context c(dir);
  stage_v28_partner_migration_part_1(c);
  stage_v28_partner_migration_part_2(c);
  stage_v28_partner_migration_part_3(c);
  auto [customer_max, supplier_partner, both_partner, cust_key, sup_key, cust_p_key, sup_p_key, both_p_key] = stage_v28_partner_migration_part_4(c);
  stage_v28_partner_migration_part_5(c, supplier_partner, both_partner, cust_key, sup_key, cust_p_key, sup_p_key, both_p_key);
  auto [aging_all, aging_ap_only] = stage_v28_partner_migration_part_6(c, cust_key, sup_key, cust_p_key, sup_p_key, both_p_key);
  auto settlement = stage_v28_partner_migration_part_7(c, cust_p_key, sup_p_key, both_p_key, aging_ap_only);
  auto found_historical_settle = stage_v28_partner_migration_part_8(c, cust_key, cust_p_key, settlement);
  stage_v28_partner_migration_part_9(c, both_p_key, aging_all, found_historical_settle);
  auto manual_partner = stage_v28_partner_migration_part_10(c, customer_max);
  auto origin_json = stage_v28_partner_migration_part_11(c, manual_partner);
  auto [sup_b_partner, sup_merged, sup_aging, sup_target_total, sup_source_split] = stage_v28_partner_migration_part_12(c, supplier_partner, origin_json);
  stage_v28_partner_migration_part_13(c, supplier_partner, sup_p_key, sup_b_partner, sup_merged, sup_aging, sup_target_total, sup_source_split);
  auto merged = stage_v28_partner_migration_part_14(c);
  auto merged_statement = stage_v28_partner_migration_part_15(c, merged);
  auto merged_again = stage_v28_partner_migration_part_16(c, merged, merged_statement);
  stage_v28_partner_migration_part_17(c, merged_again);
}




}  // namespace xiaotu::test_core
