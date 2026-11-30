// 更新意图与回滚恢复的冒烟测试：备份、意图标记、丢弃库留档、手持交接标记保留、
// 业务探针的读写与备份 SHA 校验。不启动 HTTP，也不依赖 relayup。
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "xiaotu/backup.h"
#include "xiaotu/db.h"
#include "xiaotu/error.h"
#include "xiaotu/migrations.h"
#include "xiaotu/update_intent.h"

namespace {

int g_failures = 0;

void check(bool condition, const std::string& message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << std::endl;
    ++g_failures;
  }
}

bool setting_exists(xiaotu::Db& db, const std::string& key) {
  bool found = false;
  db.read([&](xiaotu::Conn& conn) {
    xiaotu::Stmt stmt(conn, "SELECT value FROM app_setting WHERE key = ?;");
    stmt.bind(1, key);
    found = stmt.step();
  });
  return found;
}

std::int64_t probe_residue_count(xiaotu::Db& db) {
  std::int64_t count = 0;
  db.read([&](xiaotu::Conn& conn) {
    xiaotu::Stmt stmt(conn,
                      "SELECT count(*) FROM app_setting WHERE key GLOB '_update_probe_*';");
    if (stmt.step()) {
      count = stmt.i64(0);
    }
  });
  return count;
}

void insert_setting(xiaotu::Db& db, const std::string& key, const std::string& value) {
  db.write([&](xiaotu::Conn& conn) {
    xiaotu::Stmt stmt(
        conn,
        "INSERT INTO app_setting(key, value, updated_at, updated_by) "
        "VALUES(?, ?, datetime('now', 'localtime'), 'smoke');");
    stmt.bind(1, key).bind(2, value).run();
  });
}

std::filesystem::path find_prefix(const std::filesystem::path& directory,
                                  const std::string& prefix) {
  for (const auto& entry : std::filesystem::directory_iterator(directory)) {
    if (entry.path().filename().string().rfind(prefix, 0) == 0) {
      return entry.path();
    }
  }
  return {};
}

void test_rollback_restore(const std::filesystem::path& root) {
  const std::filesystem::path data = root / "rollback-data";
  const std::filesystem::path backups = data / "backups";
  std::filesystem::create_directories(data);
  const std::filesystem::path database = data / "app.db";
  const int target = xiaotu::target_schema_version();
  std::string backup_sha;

  {
    xiaotu::Db db(database, 2);
    xiaotu::migrate(db);
    insert_setting(db, "pre_backup", "keep");
    const xiaotu::BackupResult snapshot =
        xiaotu::backup_database(db, backups, "pre-update-28-to-29");
    backup_sha = xiaotu::file_sha256_hex(snapshot.path);
    // 备份之后的新写入：回滚时必须被丢弃，并出现在 rollback-*.db 里。
    insert_setting(db, "post_backup", "discard");

    xiaotu::UpdateIntentRecord intent;
    intent.state = "applying";
    intent.from_build = 28;
    intent.to_build = 29;
    intent.from_version = "1.0.32";
    intent.to_version = "1.0.33";
    intent.update_id = "smoke-update-id";
    intent.backup = snapshot.path.string();
    intent.backup_sha256 = backup_sha;
    intent.platform_signature_state = "unsigned";
    intent.unsigned_artifact = true;
    intent.started_at = xiaotu::update_timestamp_text();
    std::string error;
    check(xiaotu::write_update_intent(data, intent, &error), "写入更新意图标记");
    check(error.empty(), "写入意图标记无错误");
  }

  xiaotu::UpdateIntentRecord read_back;
  check(xiaotu::read_update_intent(data, read_back), "回滚前可读取意图标记");
  check(read_back.from_build == 28 && read_back.to_build == 29, "意图标记构建号");
  check(read_back.platform_signature_state == "unsigned", "意图标记记录无签名状态");

  const xiaotu::UpdateRollbackOutcome outcome =
      xiaotu::recover_pending_update(data, database, backups, 28, false);
  check(outcome.ok, "回滚恢复成功");
  check(outcome.restored, "旧版本启动了数据库恢复");
  check(!std::filesystem::exists(xiaotu::update_intent_path(data)), "恢复后清理意图标记");

  const std::filesystem::path rollback = find_prefix(backups, "rollback-");
  check(!rollback.empty(), "被丢弃的新库另存为 rollback-<时间戳>.db");

  {
    xiaotu::Db db(database, 1);
    check(db.schema_version() == target, "恢复后的库 schema 正确");
    check(setting_exists(db, "pre_backup"), "更新前数据恢复到主库");
    check(!setting_exists(db, "post_backup"), "备份后的新写入被丢弃");
  }
  if (!rollback.empty()) {
    xiaotu::Db discarded(rollback, 1);
    check(setting_exists(discarded, "post_backup"), "rollback 副本保留被丢弃的新写入");
  }

  bool timeline_has_restore = false;
  std::ifstream timeline(xiaotu::update_timeline_path(data));
  std::string line;
  while (std::getline(timeline, line)) {
    if (line.find("rollback_restored") != std::string::npos) {
      timeline_has_restore = true;
    }
  }
  check(timeline_has_restore, "时间线记录 rollback_restored");
}

void test_handoff_marker_kept(const std::filesystem::path& root) {
  const std::filesystem::path data = root / "handoff-data";
  const std::filesystem::path backups = data / "backups";
  std::filesystem::create_directories(data);
  const std::filesystem::path database = data / "app.db";
  xiaotu::UpdateIntentRecord intent;
  intent.state = "applying";
  intent.from_build = 28;
  intent.to_build = 29;
  intent.update_id = "handoff-id";
  std::string error;
  check(xiaotu::write_update_intent(data, intent, &error), "写入交接意图标记");

  // 新进程 build=29 且 relayup 正在等待：必须保留标记给探针使用。
  const xiaotu::UpdateRollbackOutcome pending =
      xiaotu::recover_pending_update(data, database, backups, 29, true);
  check(pending.ok && !pending.restored, "交接中不误回滚");
  check(std::filesystem::exists(xiaotu::update_intent_path(data)),
        "交接中保留意图标记");

  // 同版本但不在交接中：按已提交清理，不恢复数据库。
  const xiaotu::UpdateRollbackOutcome committed =
      xiaotu::recover_pending_update(data, database, backups, 29, false);
  check(committed.ok && !committed.restored, "已提交版本不恢复数据库");
  check(!std::filesystem::exists(xiaotu::update_intent_path(data)),
        "已提交版本清理意图标记");
}

void test_probe(const std::filesystem::path& root) {
  const std::filesystem::path data = root / "probe-data";
  const std::filesystem::path backups = data / "backups";
  std::filesystem::create_directories(data);
  xiaotu::Db db(data / "app.db", 2);
  xiaotu::migrate(db);
  const int target = xiaotu::target_schema_version();

  const xiaotu::UpdateProbeResult good =
      xiaotu::run_business_probe(db, data, target);
  check(good.ok, "正常库业务探针通过");
  check(probe_residue_count(db) == 0, "探针写事务已回滚，不留业务残留");

  const xiaotu::UpdateProbeResult wrong_schema =
      xiaotu::run_business_probe(db, data, target + 1);
  check(!wrong_schema.ok, "schema 不匹配时探针失败");

  const xiaotu::BackupResult snapshot =
      xiaotu::backup_database(db, backups, "probe-backup");
  xiaotu::UpdateIntentRecord intent;
  intent.state = "applying";
  intent.from_build = 28;
  intent.to_build = 29;
  intent.backup = snapshot.path.string();
  intent.backup_sha256 = std::string(64, '0');  // 故意错误
  std::string error;
  check(xiaotu::write_update_intent(data, intent, &error), "写入探针用意图标记");
  const xiaotu::UpdateProbeResult bad_backup =
      xiaotu::run_business_probe(db, data, target);
  check(!bad_backup.ok, "备份 SHA 不匹配时探针失败");
  xiaotu::remove_update_intent(data);

  // 探针失败不得影响主库可读。
  check(probe_residue_count(db) == 0, "探针失败后主库仍可读且无写入残留");
}

}  // namespace

int main() {
  const std::filesystem::path root =
      std::filesystem::temp_directory_path() / "xiaotu_update_intent_smoke";
  std::error_code ignored;
  std::filesystem::remove_all(root, ignored);
  std::filesystem::create_directories(root);

  test_rollback_restore(root);
  test_handoff_marker_kept(root);
  test_probe(root);

  std::filesystem::remove_all(root, ignored);
  if (g_failures != 0) {
    std::cerr << g_failures << " 项失败" << std::endl;
    return 1;
  }
  std::cout << "update_intent_smoke 全部通过" << std::endl;
  return 0;
}
