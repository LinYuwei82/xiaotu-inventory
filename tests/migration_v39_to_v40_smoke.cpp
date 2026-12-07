// 跨版本升级夹具：v39 老库带真实数据穿过 v40（stock_ledger 重建），
// 验证版本号、数据保留与 v40 新约束一并生效。

#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>

#include "xiaotu/db.h"
#include "xiaotu/migrations.h"

namespace {

int g_failures = 0;

void check(bool condition, const std::string& message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << std::endl;
    ++g_failures;
  }
}

struct LedgerRow {
  std::int64_t qty = 0;
  std::int64_t amount = 0;
  std::string batch;
  std::string expiry;
};

void insert_ledger(xiaotu::Conn& conn, std::int64_t id, std::int64_t doc_id,
                   std::int64_t line_id, std::int64_t qty, std::int64_t amount,
                   const std::string& batch) {
  xiaotu::Stmt stmt(conn,
                    "INSERT INTO stock_ledger (id, doc_id, doc_line_id, biz_type, biz_time,"
                    " warehouse_id, item_id, qty, amount_cents, created_at, batch_no,"
                    " expiry_date) VALUES (?, ?, ?, 'SAL_OUT', '2026-11-01 10:00:00', 1, 1,"
                    " ?, ?, '2026-11-01 10:00:00', ?, '');");
  stmt.bind(1, id).bind(2, doc_id).bind(3, line_id).bind(4, qty).bind(5, amount).bind(6, batch);
  stmt.run();
}

static void prepare_v39(const std::filesystem::path& file) {
  {
    xiaotu::Db db(file, 2);
    xiaotu::migrate_to(db, 39);
    check(db.schema_version() == 39, "夹具应先停在 v39");

    // v39 老库数据：仓库与商品、三条库存流水（含零金额调整行与批次预留字段）、
    // 一条记住登录令牌，用于验证重建表后数据与其它表都不受影响。
    db.write([&](xiaotu::Conn& conn) {
      xiaotu::Stmt warehouse(conn, "SELECT id FROM warehouse WHERE code = 'MAIN';");
      check(warehouse.step() && warehouse.i64(0) == 1, "默认仓库 id 应为 1");

      xiaotu::Stmt item(conn,
                        "INSERT INTO item (id, code, name, created_at, updated_at)"
                        " VALUES (1, 'IT-001', '夹具商品', '2026-11-01 09:00:00',"
                        " '2026-11-01 09:00:00');");
      item.run();

      insert_ledger(conn, 1, 100, 1001, 10, 5000, "B001");
      // v13 起允许「数量 0、金额非 0」的成本调整流水，v40 必须继续允许。
      insert_ledger(conn, 2, 101, 1002, 0, 300, "");
      // 负数数量（盘亏回冲）也必须在重建中保留。
      insert_ledger(conn, 3, 102, 1003, -2, -1000, "");

      xiaotu::Stmt token(conn,
                         "INSERT INTO local_remember_token (id, token_hash, issued_at,"
                         " expires_at, last_used_at) VALUES (1, 'hash-v39',"
                         " '2026-11-01 09:00:00', '2026-12-01 09:00:00',"
                         " '2026-11-02 09:00:00');");
      token.run();
    });
  }

}


static void check_schema_record(xiaotu::Conn& conn) {
  xiaotu::Stmt max_version(conn, "SELECT MAX(version) FROM schema_migration;");
  check(max_version.step() && max_version.i64(0) == xiaotu::target_schema_version(),
        "schema_migration 应记录到目标版本");
}

static void check_ledger_rows_after_upgrade(xiaotu::Conn& conn) {
  xiaotu::Stmt ledger(conn,
                      "SELECT id, qty, amount_cents, batch_no, expiry_date"
                      " FROM stock_ledger ORDER BY id;");
  LedgerRow rows[3];
  int count = 0;
  while (ledger.step() && count < 3) {
    rows[count].qty = ledger.i64(1);
    rows[count].amount = ledger.i64(2);
    rows[count].batch = ledger.text(3);
    rows[count].expiry = ledger.text(4);
    ++count;
  }
  check(count == 3, "v40 重建后应保留 3 条库存流水");
  check(rows[0].qty == 10 && rows[0].amount == 5000 && rows[0].batch == "B001" &&
            rows[0].expiry.empty(),
        "普通流水数量/金额/批次应原样保留");
  check(rows[1].qty == 0 && rows[1].amount == 300,
        "零数量非零金额的成本调整流水应保留");
  check(rows[2].qty == -2 && rows[2].amount == -1000, "负数回冲流水应保留");
}

static void check_other_tables_after_upgrade(xiaotu::Conn& conn) {
  xiaotu::Stmt item(conn, "SELECT name FROM item WHERE id = 1;");
  check(item.step() && item.text(0) == "夹具商品", "商品数据不应受迁移影响");

  xiaotu::Stmt token(conn,
                     "SELECT token_hash, expires_at FROM local_remember_token WHERE id = 1;");
  check(token.step() && token.text(0) == "hash-v39" &&
            token.text(1) == "2026-12-01 09:00:00",
        "记住登录令牌应保留");
}

static void check_ledger_indexes(xiaotu::Conn& conn) {
  xiaotu::Stmt indexes(conn,
                       "SELECT name FROM sqlite_master WHERE type = 'index'"
                       " AND tbl_name = 'stock_ledger' ORDER BY name;");
  int uuidx = 0;
  int plain = 0;
  while (indexes.step()) {
    const std::string name = indexes.text(0);
    if (name.rfind("uk_stock_ledger_doc_line", 0) == 0) ++uuidx;
    if (name.rfind("idx_stock_ledger_", 0) == 0) ++plain;
  }
  check(uuidx == 1, "v40 应重建 doc_line 唯一索引");
  check(plain == 2, "v40 应重建两条普通索引");
}

static void verify_v40(const std::filesystem::path& file) {
  // 重新打开并升级到最新（当前 v40）。
  {
    xiaotu::Db db(file, 2);
    check(db.schema_version() == 39, "重开老库版本应仍为 v39");
    xiaotu::migrate(db);
    check(db.schema_version() == xiaotu::target_schema_version(),
          "升级后版本应等于目标版本");
    check(xiaotu::target_schema_version() >= 40, "目标版本至少应包含 v40");

    db.read([&](xiaotu::Conn& conn) {
      check_schema_record(conn);
      check_ledger_rows_after_upgrade(conn);
      check_other_tables_after_upgrade(conn);
      check_ledger_indexes(conn);
    });

    // 新约束：数量与金额同时为 0 的流水必须被拒绝；零数量非零金额继续允许。
    bool zero_rejected = false;
    try {
      db.write([&](xiaotu::Conn& conn) {
        insert_ledger(conn, 4, 103, 1004, 0, 0, "");
      });
    } catch (...) {
      zero_rejected = true;
    }
    check(zero_rejected, "v40 应拒绝数量与金额同时为 0 的流水");
  }
}


}  // namespace

int main() {
  namespace fs = std::filesystem;
  const fs::path root = fs::temp_directory_path() / "xiaotu_migration_v39_v40";
  std::error_code ignored;
  fs::remove_all(root, ignored);
  fs::create_directories(root);
  const fs::path file = root / "app.db";

  prepare_v39(file);


  verify_v40(file);


  fs::remove_all(root, ignored);
  if (g_failures != 0) {
    std::cerr << g_failures << " 项失败" << std::endl;
    return 1;
  }
  std::cout << "migration_v39_to_v40_smoke 全部通过" << std::endl;
  return 0;
}
