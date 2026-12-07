#include "core_stage.h"

namespace xiaotu::test_core {

void stage_backup_restore_part_2(MainFixture& f, SharedState& state, auto& backup_root, auto& snapshot, auto& restored_path, auto& last_restore_audit);

auto stage_backup_restore_part_1(MainFixture& f, SharedState& state) {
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
      // 备份与恢复：快照可校验，恢复后 schema 一致，覆盖前留安全备份。
      const auto backup_root =
          std::filesystem::temp_directory_path() / "xiaotu-backup-smoke";
      std::filesystem::remove_all(backup_root);
      const auto snapshot = xiaotu::backup_database(db, backup_root / "backups", "smoke");
      check(std::filesystem::exists(snapshot.path) && snapshot.bytes > 0,
            "备份应生成非空快照");
      xiaotu::verify_database(snapshot.path);

      const auto restored_path = backup_root / "restored.db";
      // 恢复审计：命令行约定 actor=cli，成功/失败都要留痕。
      auto last_restore_audit = [](const std::filesystem::path& path) {
        xiaotu::AuditRow row;
        xiaotu::Db db(path);
        db.read([&](xiaotu::Conn& conn) {
          xiaotu::Stmt stmt(
              conn,
              "SELECT id, at, actor, action, entity, entity_id, entity_no, detail FROM audit_log"
              " WHERE action = 'restore' ORDER BY id DESC LIMIT 1;");
          if (stmt.step()) {
            row = xiaotu::AuditRow{.id = stmt.i64(0),
                                   .at = stmt.text(1),
                                   .actor = stmt.text(2),
                                   .action = stmt.text(3),
                                   .entity = stmt.text(4),
                                   .entity_id = stmt.i64(5),
                                   .entity_no = stmt.text(6),
                                   .detail = stmt.text(7)};
          }
        });
        return row;
      };
      const auto first_restore =
          xiaotu::restore_database(snapshot.path, restored_path, "cli", "命令行");
      check(first_restore.safety_backup.empty(), "目标库不存在时不应产生安全备份");
      {
        xiaotu::Db restored(restored_path);
        check(restored.schema_version() == db.schema_version(),
              "恢复后 schema 版本应与备份一致");
      }
  return std::tuple{backup_root, snapshot, restored_path, last_restore_audit};
}

void stage_backup_restore_part_2(MainFixture& f, SharedState& state, auto& backup_root, auto& snapshot, auto& restored_path, auto& last_restore_audit) {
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
        const auto audit = last_restore_audit(restored_path);
        check(audit.actor == "cli" && audit.action == "restore" && audit.entity == "database",
              "恢复成功应写 restore 审计，actor 固定为 cli");
        check(audit.entity_no == snapshot.path.filename().string(),
              "恢复审计 entity_no 应为备份文件名");
        check(audit.detail.find("命令行") != std::string::npos &&
                  audit.detail.find("schema: v") != std::string::npos,
              "恢复审计 detail 应写明来源与 schema 版本");
      }

      const auto second_restore =
          xiaotu::restore_database(snapshot.path, restored_path, "cli", "命令行");
      check(!second_restore.safety_backup.empty(), "覆盖恢复应留下 pre-restore 安全备份");
      {
        const auto audit = last_restore_audit(restored_path);
        check(audit.detail.find(second_restore.safety_backup.filename().string()) !=
                  std::string::npos,
              "恢复审计 detail 应带恢复前安全备份文件名");
      }

      // 失败也要留痕：损坏的备份在复制前就校验失败，目标库仍可写。
      const auto corrupt = backup_root / "corrupt.db";
      {
        std::ofstream out(corrupt, std::ios::binary);
        out << "not a sqlite database";
      }
      bool restore_failed = false;
      try {
        xiaotu::restore_database(corrupt, restored_path, "cli", "命令行");
      } catch (const xiaotu::AppError&) {
        restore_failed = true;
      }
      check(restore_failed, "损坏的备份应恢复失败");
      {
        const auto audit = last_restore_audit(restored_path);
        check(audit.action == "restore" && audit.detail.find("失败原因") != std::string::npos,
              "恢复失败也应写审计并说明失败原因");
      }
      std::filesystem::remove_all(backup_root);
}

void stage_backup_restore(MainFixture& f, SharedState& state) {
  auto [backup_root, snapshot, restored_path, last_restore_audit] = stage_backup_restore_part_1(f, state);
  stage_backup_restore_part_2(f, state, backup_root, snapshot, restored_path, last_restore_audit);
}

}  // namespace xiaotu::test_core
