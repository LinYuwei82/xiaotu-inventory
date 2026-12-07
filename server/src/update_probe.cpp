#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iterator>
#include <string>
#include <system_error>
#include <utility>

#include <sqlite3.h>

#include "xiaotu/backup.h"
#include "xiaotu/db.h"
#include "xiaotu/error.h"
#include "xiaotu/ids.h"
#include "xiaotu/platform.h"
#include "xiaotu/update_intent.h"

namespace xiaotu {
namespace {

bool probe_expired(std::chrono::steady_clock::time_point deadline) {
  return std::chrono::steady_clock::now() > deadline;
}

// 仅用于 Windows 失败链路演练：强制探针失败，验证 relayup 回滚与旧版本 DB 恢复。
// 正常发布不要设置该环境变量。
bool force_probe_failure(UpdateProbeResult& result) {
  const char* forced = std::getenv("XIAOTU_RELAYUP_PROBE_FAIL");
  if (forced != nullptr && std::string(forced) == "1") {
    result.error = "测试开关 XIAOTU_RELAYUP_PROBE_FAIL=1 强制探针失败";
    return true;
  }
  return false;
}

bool check_probe_schema(Db& db, int expected_schema, UpdateProbeResult& result) {
  if (db.schema_version() != expected_schema) {
    result.error = "schema 版本不匹配：数据库 v" + std::to_string(db.schema_version()) +
                   "，程序目标 v" + std::to_string(expected_schema);
    return false;
  }
  return true;
}

bool check_probe_quick(Db& db, UpdateProbeResult& result) {
  std::string quick_check;
  db.read([&](Conn& conn) {
    Stmt stmt(conn, "PRAGMA quick_check;");
    if (stmt.step()) {
      quick_check = stmt.text(0);
    }
  });
  if (quick_check != "ok") {
    result.error = "quick_check 未通过：" + quick_check;
    return false;
  }
  return true;
}

bool check_probe_tables(Db& db, UpdateProbeResult& result) {
  const char* kTables[] = {"item",          "warehouse", "stock_balance", "stock_ledger",
                           "doc_header",    "doc_line",  "app_setting"};
  std::int64_t table_count = 0;
  db.read([&](Conn& conn) {
    Stmt stmt(conn,
              "SELECT count(*) FROM sqlite_master WHERE type='table' AND name IN "
              "('item','warehouse','stock_balance','stock_ledger','doc_header','doc_line',"
              "'app_setting');");
    if (stmt.step()) {
      table_count = stmt.i64(0);
    }
  });
  if (table_count != static_cast<std::int64_t>(std::size(kTables))) {
    result.error = "关键表缺失：期望 7 张，实际 " + std::to_string(table_count);
    return false;
  }
  return true;
}

// 真实写事务：BEGIN IMMEDIATE → 写入并读回 → ROLLBACK，验证写路径与回滚都正常，
// 且不在业务表留下任何残留。
void run_probe_write_transaction(Db& db) {
  const std::string probe_key = "_update_probe_" + random_hex(8);
  db.write_raw([&](Conn& conn) {
    exec_sql(conn, "BEGIN IMMEDIATE;");
    try {
      {
        Stmt insert(conn,
                    "INSERT INTO app_setting(key, value, updated_at, updated_by) "
                    "VALUES(?, ?, datetime('now', 'localtime'), 'system');");
        insert.bind(1, probe_key).bind(2, std::string_view("ok")).run();
      }
      std::string value;
      {
        Stmt select(conn, "SELECT value FROM app_setting WHERE key = ?;");
        select.bind(1, probe_key);
        if (select.step()) {
          value = select.text(0);
        }
      }
      if (value != "ok") {
        throw AppError("UPDATE_PROBE_WRITE", "业务探针写入后读回不一致");
      }
      exec_sql(conn, "ROLLBACK;");
    } catch (...) {
      try {
        exec_sql(conn, "ROLLBACK;");
      } catch (...) {
      }
      throw;
    }
  });
}

void probe_read_load(Db& db) {
  db.read([&](Conn& conn) {
    Stmt balance(conn, "SELECT count(*) FROM stock_balance;");
    if (balance.step()) {
      (void)balance.i64(0);
    }
    Stmt headers(conn, "SELECT count(*) FROM doc_header;");
    if (headers.step()) {
      (void)headers.i64(0);
    }
  });
}

bool check_probe_backup(const std::filesystem::path& data_dir, UpdateProbeResult& result) {
  UpdateIntentRecord intent;
  if (!read_update_intent(data_dir, intent) || intent.backup.empty()) {
    return true;
  }
  const std::filesystem::path backup = path_from_utf8(intent.backup);
  std::error_code ec;
  if (!std::filesystem::exists(backup, ec)) {
    result.error = "更新前备份不存在：" + intent.backup;
    return false;
  }
  if (!intent.backup_sha256.empty()) {
    const std::string actual = file_sha256_hex(backup);
    if (actual != intent.backup_sha256) {
      result.error = "更新前备份 SHA-256 不匹配";
      return false;
    }
  }
  return true;
}

}  // namespace

UpdateProbeResult run_business_probe(Db& db, const std::filesystem::path& data_dir,
                                     int expected_schema) {
  UpdateProbeResult result;
  if (force_probe_failure(result)) {
    return result;
  }
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
  try {
    if (!check_probe_schema(db, expected_schema, result)) return result;
    if (!check_probe_quick(db, result)) return result;
    if (probe_expired(deadline)) {
      result.error = "业务探针超时（quick_check 之后）";
      return result;
    }
    if (!check_probe_tables(db, result)) return result;
    run_probe_write_transaction(db);
    if (probe_expired(deadline)) {
      result.error = "业务探针超时（写事务之后）";
      return result;
    }
    probe_read_load(db);
    if (!check_probe_backup(data_dir, result)) return result;
    result.ok = true;
    return result;
  } catch (const std::exception& error) {
    result.error = std::string("业务探针异常：") + error.what();
    return result;
  }
}

}  // namespace xiaotu
