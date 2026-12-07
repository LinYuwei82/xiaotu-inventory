#include "core_partner_migration.h"

namespace xiaotu::test_core {

void stage_v28_partner_migration_part_1(V28Context& c);
void stage_v28_partner_migration_part_2(V28Context& c);
void stage_v28_partner_migration_part_3(V28Context& c);
void stage_v28_partner_migration_part_5(V28Context& c, std::int64_t& supplier_partner, std::int64_t& both_partner, std::string& cust_key, std::string& sup_key, std::string& cust_p_key, std::string& sup_p_key, std::string& both_p_key);
void stage_v28_partner_migration_part_9(V28Context& c, std::string& both_p_key, std::vector<xiaotu::AgingRow>& aging_all, bool& found_historical_settle);
void stage_v28_partner_migration_part_13(V28Context& c, std::int64_t& supplier_partner, std::string& sup_p_key, std::int64_t& sup_b_partner, xiaotu::PartnerMergeOutcome& sup_merged, std::vector<xiaotu::AgingRow>& sup_aging, std::int64_t& sup_target_total, bool& sup_source_split);
void stage_v28_partner_migration_part_17(V28Context& c, xiaotu::PartnerMergeOutcome& merged_again);

void stage_v28_partner_migration_part_1(V28Context& c);
void stage_v28_partner_migration_part_2(V28Context& c);
void stage_v28_partner_migration_part_3(V28Context& c);
auto stage_v28_partner_migration_part_4(V28Context& c);
void stage_v28_partner_migration_part_5(V28Context& c, std::int64_t& supplier_partner, std::int64_t& both_partner, std::string& cust_key, std::string& sup_key, std::string& cust_p_key, std::string& sup_p_key, std::string& both_p_key);
auto stage_v28_partner_migration_part_6(V28Context& c, auto& cust_key, auto& sup_key, auto& cust_p_key, auto& sup_p_key, auto& both_p_key);
auto stage_v28_partner_migration_part_7(V28Context& c, auto& cust_p_key, auto& sup_p_key, auto& both_p_key, auto& aging_ap_only);

auto stage_v28_partner_migration_part_8(V28Context& c, auto& cust_key, auto& cust_p_key, auto& settlement);
void stage_v28_partner_migration_part_9(V28Context& c, std::string& both_p_key, std::vector<xiaotu::AgingRow>& aging_all, bool& found_historical_settle);
auto stage_v28_partner_migration_part_10(V28Context& c, auto& customer_max);
auto stage_v28_partner_migration_part_11(V28Context& c, auto& manual_partner);
auto stage_v28_partner_migration_part_12(V28Context& c, auto& supplier_partner, auto& origin_json);
void stage_v28_partner_migration_part_13(V28Context& c, std::int64_t& supplier_partner, std::string& sup_p_key, std::int64_t& sup_b_partner, xiaotu::PartnerMergeOutcome& sup_merged, std::vector<xiaotu::AgingRow>& sup_aging, std::int64_t& sup_target_total, bool& sup_source_split);
auto stage_v28_partner_migration_part_14(V28Context& c);
auto stage_v28_partner_migration_part_15(V28Context& c, auto& merged);
auto stage_v28_partner_migration_part_16(V28Context& c, auto& merged, auto& merged_statement);
void stage_v28_partner_migration_part_17(V28Context& c, xiaotu::PartnerMergeOutcome& merged_again);


void stage_v28_partner_migration_part_9(V28Context& c, std::string& both_p_key, std::vector<xiaotu::AgingRow>& aging_all, bool& found_historical_settle) {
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
        check(found_historical_settle, "按 P: 查询收付款明细应包含历史 C: 记录");

        // T: 键保持按名称独立，不并入同名的 P: 行。
        bool t_independent = false;
        for (const auto& row : aging_all) {
          if (row.partner_key == "T:老文本单位" && row.direction == 1 &&
              row.total_cents == 100) {
            t_independent = true;
          }
        }
        check(t_independent, "T: 键应保持按名称独立");

        // 档案不存在时不产出悬空 P:，退回 T: 文本键。
        mig.read([&](xiaotu::Conn& conn) {
          check(xiaotu::partner_key_for_archive(conn, xiaotu::PartnerSide::Supplier, 987654321,
                                                "无档案单位", true) == "T:无档案单位",
                "档案不存在时应回落到 T: 文本键");
        });

        // 兼买卖单位补一条应收后，方向以台账两边都有为准，默认应收。
        mig.write([&](xiaotu::Conn& conn) {
          xiaotu::Stmt stmt(conn,
                            "INSERT INTO ar_ap_entry (id, doc_id, doc_no, doc_type, direction,"
                            " partner_id, partner_name, partner_key, biz_date, due_date,"
                            " amount_cents, settled_cents, status, created_at, created_by)"
                            " VALUES (?, 0, '解析', 'OPENING_AR', 1, 0, '兼买卖单位', ?, ?, '',"
                            " 200, 0, 'OPEN', ?, 'test');");
          stmt.bind(1, xiaotu::next_id())
              .bind(2, both_p_key)
              .bind(3, kToday)
              .bind(4, kToday + " 00:00:00")
              .run();
        });
        mig.read([&](xiaotu::Conn& conn) {
          check(xiaotu::partner_key_direction(conn, both_p_key) == 1,
                "兼买卖单位台账两边都有时默认应收，不按角色硬推");
        });

        // 来源标记：历史迁移默认 MANUAL，首次引用补建 AUTO_ARCHIVE，归并预览能区分。
}




void stage_v28_partner_migration_part_13(V28Context& c, std::int64_t& supplier_partner, std::string& sup_p_key, std::int64_t& sup_b_partner, xiaotu::PartnerMergeOutcome& sup_merged, std::vector<xiaotu::AgingRow>& sup_aging, std::int64_t& sup_target_total, bool& sup_source_split) {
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
        for (const auto& row : sup_aging) {
          if (row.partner_key == sup_p_key) sup_target_total = row.total_cents;
          if (row.partner_key == "S:" + std::to_string(sup_b.id)) sup_source_split = true;
        }
        check(sup_target_total == 1300 && !sup_source_split,
              "供应商合并后 S: 历史键应归到保留档案一行");
        const auto partner_list = xiaotu::partner_rows(mig);
        bool supplier_ids_ok = false;
        for (const auto& row : partner_list) {
          if (row.id == sup_b_partner) {
            supplier_ids_ok = row.merged_into == supplier_partner &&
                              std::find(row.supplier_ids.begin(), row.supplier_ids.end(),
                                        sup_b.id) != row.supplier_ids.end();
          }
        }
        check(supplier_ids_ok, "合并后的 partner 清单应带出供应商旧 id 供界面隐藏");
        xiaotu::partner_merge_undo(mig, sup_merged.log_id, "test");
        const auto sup_aging_undone = mig_reports.finance.ar_ap_aging(-1, kToday);
        std::int64_t sup_target_undone = 0;
        std::int64_t sup_source_undone = 0;
        for (const auto& row : sup_aging_undone) {
          if (row.partner_key == sup_p_key) sup_target_undone = row.total_cents;
          if (row.partner_key == "P:" + std::to_string(sup_b_partner)) {
            sup_source_undone = row.total_cents;
          }
        }
        check(sup_target_undone == 1000 && sup_source_undone == 300,
              "撤销供应商合并后账龄应回到两条档案");

        // 合并动作：两条客户档案合并后，台账、账龄与对账单归到保留档案一行且金额相加。
}




void stage_v28_partner_migration_part_17(V28Context& c, xiaotu::PartnerMergeOutcome& merged_again) {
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
                            " VALUES (?, 0, '合并后', 'OPENING_AR', 1, ?, '迁移客户乙', ?, ?, '',"
                            " 900, 0, 'OPEN', ?, 'test');");
          stmt.bind(1, xiaotu::next_id())
              .bind(2, cust_b.id)
              .bind(3, "P:" + std::to_string(cust_b.id))
              .bind(4, kToday)
              .bind(5, kToday + " 00:00:00")
              .run();
        });
        const std::string undo_blocker =
            xiaotu::partner_merge_undo_blocker(mig, merged_again.log_id);
        check(undo_blocker.find("新业务") != std::string::npos,
              "合并后有新业务时应给出撤销拒绝原因");
        bool undo_rejected = false;
        try {
          xiaotu::partner_merge_undo(mig, merged_again.log_id, "test");
        } catch (const xiaotu::AppError& error) {
          undo_rejected = error.code() == "MERGE_UNDO_BLOCKED";
        }
        check(undo_rejected, "合并后新写业务再撤销应被拒绝");
        mig.read([&](xiaotu::Conn& conn) {
          xiaotu::Stmt source(conn, "SELECT merged_into FROM partner WHERE id = ?;");
          source.bind(1, cust_b.id);
          check(source.step() && source.i64(0) == cust_a.id,
                "撤销被拒绝时不应做半截还原");
          xiaotu::Stmt log(conn, "SELECT undone_at FROM partner_merge_log WHERE id = ?;");
          log.bind(1, merged_again.log_id);
          check(log.step() && log.text(0).empty(), "被拒绝的撤销不应把日志标记为已撤销");
          xiaotu::Stmt audit(conn,
                             "SELECT COUNT(*) FROM audit_log WHERE action = 'partner_merge';");
          check(audit.step() && audit.i64(0) == 3, "每次合并都应独立写审计日志");
        });
}


}  // namespace xiaotu::test_core
