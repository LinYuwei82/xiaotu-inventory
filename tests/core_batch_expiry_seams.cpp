#include "core_stage.h"

namespace xiaotu::test_core {

void stage_batch_expiry_seams(MainFixture& f, SharedState& state) {
      auto& db = f.db;
      // v35 数据缝：批次/保质期只为将来预留。两列存在、默认空串，现有单据与流水写入后仍为空。
      db.read([&](xiaotu::Conn& conn) {
        const auto empty_default = [&](const char* table, const char* column) {
          xiaotu::Stmt stmt(conn, std::string("PRAGMA table_info(") + table + ");");
          while (stmt.step()) {
            if (stmt.text(1) == column) return stmt.text(4) == "''";
          }
          return false;
        };
        check(empty_default("doc_line", "batch_no"), "doc_line.batch_no 应存在且默认为空串");
        check(empty_default("doc_line", "expiry_date"), "doc_line.expiry_date 应存在且默认为空串");
        check(empty_default("stock_ledger", "batch_no"),
              "stock_ledger.batch_no 应存在且默认为空串");
        check(empty_default("stock_ledger", "expiry_date"),
              "stock_ledger.expiry_date 应存在且默认为空串");

        xiaotu::Stmt line_rows(conn, "SELECT COUNT(*) FROM doc_line;");
        xiaotu::Stmt line_filled(
            conn, "SELECT COUNT(*) FROM doc_line WHERE batch_no <> '' OR expiry_date <> '';");
        check(line_rows.step() && line_rows.i64(0) > 0, "单据明细应有数据用于验证数据缝");
        check(line_filled.step() && line_filled.i64(0) == 0,
              "现有单据明细的批次/保质期应保持为空串");

        xiaotu::Stmt ledger_rows(conn, "SELECT COUNT(*) FROM stock_ledger;");
        xiaotu::Stmt ledger_filled(
            conn,
            "SELECT COUNT(*) FROM stock_ledger WHERE batch_no <> '' OR expiry_date <> '';");
        check(ledger_rows.step() && ledger_rows.i64(0) > 0, "库存流水应有数据用于验证数据缝");
        check(ledger_filled.step() && ledger_filled.i64(0) == 0,
              "现有库存流水的批次/保质期应保持为空串");
      });
}

}  // namespace xiaotu::test_core
