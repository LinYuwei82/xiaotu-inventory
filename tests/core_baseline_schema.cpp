#include "core_stage.h"

namespace xiaotu::test_core {

using StringRows = std::vector<std::string>;

static StringRows schema_rows(xiaotu::Db& db) {
  StringRows rows;
  db.read([&](xiaotu::Conn& conn) {
    xiaotu::Stmt stmt(conn,
                      "SELECT type, name, tbl_name, COALESCE(sql, '')"
                      " FROM sqlite_master"
                      " WHERE type IN ('table', 'index', 'trigger', 'view')"
                      "   AND name NOT LIKE 'sqlite_%' AND name <> 'schema_migration'"
                      " ORDER BY type, name;");
    while (stmt.step()) {
      rows.push_back(stmt.text(0) + "|" + stmt.text(1) + "|" + stmt.text(2) + "|" +
                     stmt.text(3));
    }
  });
  return rows;
}

static StringRows detail_rows(xiaotu::Db& db) {
  StringRows rows;
  db.read([&](xiaotu::Conn& conn) {
    std::vector<std::string> tables;
    xiaotu::Stmt names(conn,
                       "SELECT name FROM sqlite_master WHERE type = 'table'"
                       " AND name NOT LIKE 'sqlite_%' AND name <> 'schema_migration'"
                       " ORDER BY name;");
    while (names.step()) tables.push_back(names.text(0));
    for (const auto& table : tables) {
      xiaotu::Stmt cols(conn,
                        "SELECT cid, name, type, \"notnull\", COALESCE(dflt_value, ''), pk"
                        " FROM pragma_table_info('" + table + "') ORDER BY cid;");
      while (cols.step()) {
        rows.push_back(table + "|col|" + std::to_string(cols.i64(0)) + "|" + cols.text(1) +
                       "|" + cols.text(2) + "|" + std::to_string(cols.i64(3)) + "|" +
                       cols.text(4) + "|" + std::to_string(cols.i64(5)));
      }
      xiaotu::Stmt indexes(conn,
                           "SELECT seq, name, \"unique\", origin, partial"
                           " FROM pragma_index_list('" + table + "') ORDER BY seq;");
      while (indexes.step()) {
        const std::string index = indexes.text(1);
        rows.push_back(table + "|idx|" + index + "|" + std::to_string(indexes.i64(2)) +
                       "|" + indexes.text(3) + "|" + std::to_string(indexes.i64(4)));
        xiaotu::Stmt index_cols(conn,
                                "SELECT seqno, cid, name FROM pragma_index_info('" + index +
                                    "') ORDER BY seqno;");
        while (index_cols.step()) {
          rows.push_back(table + "|idxcol|" + index + "|" +
                         std::to_string(index_cols.i64(0)) + "|" +
                         std::to_string(index_cols.i64(1)) + "|" + index_cols.text(2));
        }
      }
    }
  });
  return rows;
}

static StringRows seed_rows(xiaotu::Db& db) {
  StringRows rows;
  db.read([&](xiaotu::Conn& conn) {
    auto append = [&](const char* sql, int columns) {
      xiaotu::Stmt stmt(conn, sql);
      while (stmt.step()) {
        std::string line;
        for (int column = 0; column < columns; ++column) {
          if (column > 0) line += '|';
          line += stmt.text(column);
        }
        rows.push_back(line);
      }
    };
    append("SELECT id, code, name, is_default FROM warehouse ORDER BY id;", 4);
    append("SELECT id, code, name, is_builtin FROM app_role ORDER BY id;", 4);
    append("SELECT role_id, permission FROM app_role_permission"
           " ORDER BY role_id, permission;", 2);
    append("SELECT id, username, display_name, role_id, status, is_deleted"
           " FROM app_user ORDER BY id;", 6);
    append("SELECT id, code, name, status FROM unit ORDER BY id;", 4);
    append("SELECT key, value FROM app_setting ORDER BY key;", 2);
    append("SELECT id, code, name, kind FROM fund_account ORDER BY id;", 4);
  });
  return rows;
}

static void build_stepwise(xiaotu::Db& db) {
  for (const auto& migration : xiaotu::all_migrations()) {
    db.write_raw([&](xiaotu::Conn& conn) {
      xiaotu::exec_sql(conn, "BEGIN IMMEDIATE;");
      try {
        xiaotu::exec_sql(conn, migration.sql);
        xiaotu::exec_sql(conn, "PRAGMA user_version = " +
                                   std::to_string(migration.version) + ";");
        xiaotu::exec_sql(conn, "COMMIT;");
      } catch (...) {
        try { xiaotu::exec_sql(conn, "ROLLBACK;"); } catch (...) {}
        throw;
      }
    });
  }
  db.write_raw([&](xiaotu::Conn& conn) {
    xiaotu::exec_sql(conn,
                     "INSERT OR IGNORE INTO fund_account"
                     " (id, code, name, kind, account_no, bank_name, opening_cents,"
                     "  sort_order, status, is_deleted, created_at, created_by,"
                     "  updated_at, updated_by)"
                     " VALUES (1, 'CASH', '现金', 'CASH', '', '', 0, 10, 1, 0,"
                     "         datetime('now', 'localtime'), 'system',"
                     "         datetime('now', 'localtime'), 'system');");
  });
}

void stage_baseline_schema(const fs::path& dir) {
  const auto baseline_dir = dir / "baseline-v40";
  const auto steps_dir = dir / "steps-v40";
  fs::create_directories(baseline_dir);
  fs::create_directories(steps_dir);
  xiaotu::Db baseline(baseline_dir / "app.db", 2);
  xiaotu::migrate(baseline);
  check(baseline.schema_version() == xiaotu::target_schema_version(),
        "基线建库应到达最新结构版本");
  baseline.read([&](xiaotu::Conn& conn) {
    xiaotu::Stmt recorded(conn, "SELECT COUNT(*), MAX(version) FROM schema_migration;");
    check(recorded.step() &&
              recorded.i64(0) == static_cast<std::int64_t>(xiaotu::all_migrations().size()) &&
              recorded.i64(1) == xiaotu::target_schema_version(),
          "基线建库应登记全部版本记录");
  });
  xiaotu::Db steps(steps_dir / "app.db", 2);
  build_stepwise(steps);
  check(schema_rows(baseline) == schema_rows(steps),
        "基线与逐版建库的 sqlite_master 应完全一致");
  check(detail_rows(baseline) == detail_rows(steps),
        "基线与逐版建库的表列与索引定义应完全一致");
  check(seed_rows(baseline) == seed_rows(steps),
        "基线与逐版建库的内置数据应完全一致");
}

}  // namespace xiaotu::test_core
