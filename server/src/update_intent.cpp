#include "xiaotu/update_intent.h"

#include <sqlite3.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "xiaotu/backup.h"
#include "xiaotu/error.h"
#include "xiaotu/ids.h"
#include "xiaotu/log.h"
#include "xiaotu/migrations.h"
#include "xiaotu/platform.h"

namespace xiaotu {
namespace {

std::tm utc_time(std::time_t seconds) {
  std::tm out{};
#if defined(_WIN32)
  gmtime_s(&out, &seconds);
#else
  gmtime_r(&seconds, &out);
#endif
  return out;
}

std::string timestamp_tag() {
  const std::time_t seconds = std::time(nullptr);
  const std::tm local = local_time(seconds);
  char buffer[32] = {};
  std::strftime(buffer, sizeof(buffer), "%Y%m%d-%H%M%S", &local);
  return buffer;
}

std::filesystem::path unique_path(const std::filesystem::path& directory,
                                  const std::string& stem) {
  std::filesystem::path candidate = directory / (stem + ".db");
  int suffix = 1;
  while (std::filesystem::exists(candidate)) {
    candidate = directory / (stem + "-" + std::to_string(suffix++) + ".db");
  }
  return candidate;
}

void write_json_atomic(const std::filesystem::path& target, const nlohmann::json& body,
                       std::string* error) {
  std::error_code ec;
  std::filesystem::create_directories(target.parent_path(), ec);
  std::filesystem::path temporary = target;
  temporary += ".tmp";
  {
    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    if (!output) {
      if (error != nullptr) *error = "无法写入 " + path_to_utf8(temporary);
      return;
    }
    output << body.dump(2) << '\n';
    output.flush();
    if (!output) {
      if (error != nullptr) *error = "写入失败：" + path_to_utf8(temporary);
      return;
    }
  }
  std::filesystem::rename(temporary, target, ec);
  if (ec) {
    // Windows 上 rename 不覆盖已有文件；先删再改名，文件很小，窗口可接受。
    std::error_code ignored;
    std::filesystem::remove(target, ignored);
    ec.clear();
    std::filesystem::rename(temporary, target, ec);
  }
  if (ec && error != nullptr) {
    *error = "替换 " + path_to_utf8(target) + " 失败：" + ec.message();
  }
}

nlohmann::json intent_json(const UpdateIntentRecord& record) {
  return nlohmann::json{
      {"state", record.state},
      {"from_build", record.from_build},
      {"to_build", record.to_build},
      {"from_version", record.from_version},
      {"to_version", record.to_version},
      {"update_id", record.update_id},
      {"backup", record.backup},
      {"backup_sha256", record.backup_sha256},
      {"schema_changed", record.schema_changed},
      {"platform_signed", record.platform_signed},
      {"unsigned_artifact", record.unsigned_artifact},
      {"platform_signature_state", record.platform_signature_state},
      {"platform_signature_status", record.platform_signature_status},
      {"platform_signature_detail", record.platform_signature_detail},
      {"started_at", record.started_at},
      {"last_error", record.last_error},
  };
}

}  // namespace

std::filesystem::path update_intent_path(const std::filesystem::path& data_dir) {
  return data_dir / "update-intent.json";
}

std::filesystem::path update_timeline_path(const std::filesystem::path& data_dir) {
  return data_dir / "update-timeline.jsonl";
}

std::string update_timestamp_text() {
  const std::time_t seconds = std::time(nullptr);
  const std::tm utc = utc_time(seconds);
  char buffer[32] = {};
  std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc);
  return buffer;
}

bool read_update_intent(const std::filesystem::path& data_dir, UpdateIntentRecord& out) {
  std::ifstream input(update_intent_path(data_dir), std::ios::binary);
  if (!input) {
    return false;
  }
  try {
    const nlohmann::json body = nlohmann::json::parse(input);
    UpdateIntentRecord record;
    record.state = body.value("state", std::string("prepared"));
    record.from_build = body.value("from_build", 0);
    record.to_build = body.value("to_build", 0);
    record.from_version = body.value("from_version", std::string{});
    record.to_version = body.value("to_version", std::string{});
    record.update_id = body.value("update_id", std::string{});
    record.backup = body.value("backup", std::string{});
    record.backup_sha256 = body.value("backup_sha256", std::string{});
    record.schema_changed = body.value("schema_changed", true);
    record.platform_signed = body.value("platform_signed", false);
    record.unsigned_artifact = body.value("unsigned_artifact", true);
    record.platform_signature_state =
        body.value("platform_signature_state", std::string("not_checked"));
    record.platform_signature_status = body.value("platform_signature_status", 0L);
    record.platform_signature_detail =
        body.value("platform_signature_detail", std::string{});
    record.started_at = body.value("started_at", std::string{});
    record.last_error = body.value("last_error", std::string{});
    out = std::move(record);
    return true;
  } catch (const std::exception& error) {
    log_error(std::string("更新意图标记无法解析：") + error.what());
    return false;
  }
}

bool write_update_intent(const std::filesystem::path& data_dir, const UpdateIntentRecord& record,
                         std::string* error) {
  write_json_atomic(update_intent_path(data_dir), intent_json(record), error);
  return error == nullptr || error->empty();
}

bool update_intent_state(const std::filesystem::path& data_dir, const std::string& state,
                         const std::string& detail, std::string* error) {
  UpdateIntentRecord record;
  if (!read_update_intent(data_dir, record)) {
    if (error != nullptr) *error = "更新意图标记不存在";
    return false;
  }
  record.state = state;
  record.last_error = detail;
  return write_update_intent(data_dir, record, error);
}

void remove_update_intent(const std::filesystem::path& data_dir) {
  std::error_code ignored;
  std::filesystem::remove(update_intent_path(data_dir), ignored);
}

void append_update_timeline(const std::filesystem::path& data_dir, const std::string& event,
                            const std::string& detail) {
  try {
    const std::filesystem::path path = update_timeline_path(data_dir);
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream output(path, std::ios::binary | std::ios::app);
    if (!output) {
      return;
    }
    output << nlohmann::json{{"at", update_timestamp_text()}, {"event", event}, {"detail", detail}}
                  .dump()
           << '\n';
  } catch (const std::exception& error) {
    log_warn(std::string("写入更新时间线失败：") + error.what());
  }
}

void prune_update_backups(const std::filesystem::path& backup_dir, int keep) {
  if (keep < 0) {
    keep = 0;
  }
  std::error_code ec;
  std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> files;
  for (std::filesystem::directory_iterator it(backup_dir, ec), end; !ec && it != end;
       it.increment(ec)) {
    if (!it->is_regular_file(ec)) {
      continue;
    }
    const std::string name = it->path().filename().string();
    if (name.find("-pre-update-") == std::string::npos ||
        it->path().extension() != ".db") {
      continue;
    }
    files.emplace_back(it->last_write_time(ec), it->path());
  }
  if (files.size() <= static_cast<std::size_t>(keep)) {
    return;
  }
  std::sort(files.begin(), files.end(), [](const auto& left, const auto& right) {
    return left.first > right.first;
  });
  for (std::size_t index = static_cast<std::size_t>(keep); index < files.size(); ++index) {
    std::error_code ignored;
    std::filesystem::remove(files[index].second, ignored);
    if (!ignored) {
      log_info("清理旧更新前备份 " + path_to_utf8(files[index].second));
    }
  }
}

void checkpoint_database(Db& db) {
  db.write_raw([](Conn& conn) { exec_sql(conn, "PRAGMA wal_checkpoint(TRUNCATE);"); });
}

UpdateRollbackOutcome recover_pending_update(const std::filesystem::path& data_dir,
                                             const std::filesystem::path& database_path,
                                             const std::filesystem::path& backup_dir,
                                             int current_build, bool handoff_pending) {
  UpdateRollbackOutcome outcome;
  UpdateIntentRecord intent;
  if (!read_update_intent(data_dir, intent)) {
    return outcome;
  }
  if (intent.state == "committed") {
    remove_update_intent(data_dir);
    append_update_timeline(data_dir, "intent_committed_cleanup", "清理已提交的更新意图");
    return outcome;
  }
  if (intent.state != "applying") {
    // prepared 表示还没真正交接；若是旧版本自己留下的，直接丢弃，不恢复数据库。
    if (intent.from_build == current_build) {
      append_update_timeline(data_dir, "intent_discarded",
                             "state=" + intent.state + " 未进入 applying，丢弃标记");
      remove_update_intent(data_dir);
    } else if (current_build == intent.to_build) {
      // 新版本已经正常启动但没有走到 handoff（例如手工启动），标记已无意义。
      append_update_timeline(data_dir, "intent_committed_by_new_build",
                             "state=" + intent.state + " current_build=" +
                                 std::to_string(current_build));
      remove_update_intent(data_dir);
    }
    return outcome;
  }
  if (intent.from_build != current_build) {
    if (handoff_pending) {
      // relayup 正在等待本进程报告；保留标记，探针通过后再置 committed 并删除。
      append_update_timeline(data_dir, "handoff_marker_kept",
                             "current_build=" + std::to_string(current_build) +
                                 " from_build=" + std::to_string(intent.from_build));
      return outcome;
    }
    if (current_build == intent.to_build) {
      append_update_timeline(data_dir, "intent_committed_by_new_build",
                             "current_build=" + std::to_string(current_build) +
                                 " to_build=" + std::to_string(intent.to_build));
      remove_update_intent(data_dir);
    }
    return outcome;
  }

  append_update_timeline(data_dir, "rollback_begin",
                         "from=" + std::to_string(intent.from_build) +
                             " to=" + std::to_string(intent.to_build) +
                             " update_id=" + intent.update_id + " started_at=" + intent.started_at);
  log_warn("检测到未完成更新，准备用更新前备份回滚：from_build=" +
           std::to_string(intent.from_build) + " to_build=" + std::to_string(intent.to_build) +
           " update_id=" + intent.update_id);
  if (intent.backup.empty()) {
    outcome.ok = false;
    outcome.message = "更新意图标记缺少备份路径，拒绝启动以保留现场";
    append_update_timeline(data_dir, "rollback_failed", outcome.message);
    log_error(outcome.message);
    return outcome;
  }
  const std::filesystem::path backup = path_from_utf8(intent.backup);
  std::error_code ec;
  if (!std::filesystem::exists(backup, ec)) {
    outcome.ok = false;
    outcome.message = "更新前备份不存在：" + intent.backup + "，拒绝启动以保留现场";
    append_update_timeline(data_dir, "rollback_failed", outcome.message);
    log_error(outcome.message);
    return outcome;
  }
  if (!intent.backup_sha256.empty()) {
    try {
      const std::string actual = file_sha256_hex(backup);
      if (actual != intent.backup_sha256) {
        outcome.ok = false;
        outcome.message = "更新前备份 SHA-256 不匹配（期望 " + intent.backup_sha256 +
                          "，实际 " + actual + "），拒绝启动以保留现场";
        append_update_timeline(data_dir, "rollback_failed", outcome.message);
        log_error(outcome.message);
        return outcome;
      }
    } catch (const std::exception& error) {
      outcome.ok = false;
      outcome.message = std::string("校验更新前备份失败：") + error.what();
      append_update_timeline(data_dir, "rollback_failed", outcome.message);
      log_error(outcome.message);
      return outcome;
    }
  }

  try {
    const RestoreResult restored =
        restore_database(backup, database_path, "system", "更新回滚", backup_dir);
    // restore_database 在覆盖前会留一份安全备份，内容就是被丢弃的新库。
    // 按约定另存为 rollback-<时间戳>.db，并保留 restore 结果用于日志。
    std::filesystem::path discarded;
    if (!restored.safety_backup.empty()) {
      const std::filesystem::path target =
          unique_path(backup_dir, "rollback-" + timestamp_tag());
      std::error_code rename_error;
      std::filesystem::rename(restored.safety_backup, target, rename_error);
      if (rename_error) {
        discarded = restored.safety_backup;
        log_warn("回滚副本改名失败，保留原名：" + path_to_utf8(discarded) + "：" +
                 rename_error.message());
      } else {
        discarded = target;
      }
    }
    outcome.restored = true;
    remove_update_intent(data_dir);
    std::string detail = "from=" + std::to_string(intent.from_build) +
                         " to=" + std::to_string(intent.to_build) +
                         " update_id=" + intent.update_id +
                         " schema=v" + std::to_string(restored.schema_version) +
                         " backup=" + intent.backup;
    if (!discarded.empty()) {
      detail += " discarded=" + path_to_utf8(discarded);
    }
    append_update_timeline(data_dir, "rollback_restored", detail);
    log_info("已用更新前备份恢复数据库：" + detail);
  } catch (const std::exception& error) {
    outcome.ok = false;
    outcome.message = std::string("回滚恢复失败：") + error.what();
    append_update_timeline(data_dir, "rollback_failed", outcome.message);
    log_error(outcome.message);
  }
  return outcome;
}

UpdateProbeResult run_business_probe(Db& db, const std::filesystem::path& data_dir,
                                     int expected_schema) {
  UpdateProbeResult result;
  // 仅用于 Windows 失败链路演练：强制探针失败，验证 relayup 回滚与旧版本 DB 恢复。
  // 正常发布不要设置该环境变量。
  const char* forced = std::getenv("XIAOTU_RELAYUP_PROBE_FAIL");
  if (forced != nullptr && std::string(forced) == "1") {
    result.error = "测试开关 XIAOTU_RELAYUP_PROBE_FAIL=1 强制探针失败";
    return result;
  }
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
  auto expired = [&deadline]() { return std::chrono::steady_clock::now() > deadline; };
  try {
    if (db.schema_version() != expected_schema) {
      result.error = "schema 版本不匹配：数据库 v" + std::to_string(db.schema_version()) +
                     "，程序目标 v" + std::to_string(expected_schema);
      return result;
    }
    std::string quick_check;
    db.read([&](Conn& conn) {
      Stmt stmt(conn, "PRAGMA quick_check;");
      if (stmt.step()) {
        quick_check = stmt.text(0);
      }
    });
    if (quick_check != "ok") {
      result.error = "quick_check 未通过：" + quick_check;
      return result;
    }
    if (expired()) {
      result.error = "业务探针超时（quick_check 之后）";
      return result;
    }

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
      return result;
    }

    // 真实写事务：BEGIN IMMEDIATE → 写入并读回 → ROLLBACK，验证写路径与回滚都正常，
    // 且不在业务表留下任何残留。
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
    if (expired()) {
      result.error = "业务探针超时（写事务之后）";
      return result;
    }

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

    UpdateIntentRecord intent;
    if (read_update_intent(data_dir, intent) && !intent.backup.empty()) {
      const std::filesystem::path backup = path_from_utf8(intent.backup);
      std::error_code ec;
      if (!std::filesystem::exists(backup, ec)) {
        result.error = "更新前备份不存在：" + intent.backup;
        return result;
      }
      if (!intent.backup_sha256.empty()) {
        const std::string actual = file_sha256_hex(backup);
        if (actual != intent.backup_sha256) {
          result.error = "更新前备份 SHA-256 不匹配";
          return result;
        }
      }
    }
    result.ok = true;
    return result;
  } catch (const std::exception& error) {
    result.error = std::string("业务探针异常：") + error.what();
    return result;
  }
}

}  // namespace xiaotu
