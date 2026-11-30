#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

#include "xiaotu/db.h"

namespace xiaotu {

// 更新意图标记：写在数据目录下的 update-intent.json。
//
// 旧版本触发 relayup 交接前先把「将要更新到哪个版本、更新前备份在哪、备份哈希」
// 落盘；新版本探针通过并收到 relayup ack 后删除标记。如果新版本失败、超时或被
// relayup 回滚，旧版本下次启动会看到 state=applying 且 from_build 等于自身 build，
// 先用备份恢复数据库再对外服务。
struct UpdateIntentRecord {
  std::string state = "prepared";  // prepared / applying / committed
  int from_build = 0;
  int to_build = 0;
  std::string from_version;
  std::string to_version;
  std::string update_id;
  // 更新前备份的绝对路径与 SHA-256；回滚时两者都必须匹配。
  std::string backup;
  std::string backup_sha256;
  bool schema_changed = true;
  // P0 平台签名策略：清单 Ed25519 始终校验；WinVerifyTrust 只记录不拒绝。
  bool platform_signed = false;
  bool unsigned_artifact = true;
  std::string platform_signature_state = "not_checked";
  long platform_signature_status = 0;
  std::string platform_signature_detail;
  std::string started_at;
  std::string last_error;
};

std::filesystem::path update_intent_path(const std::filesystem::path& data_dir);
std::filesystem::path update_timeline_path(const std::filesystem::path& data_dir);

std::string update_timestamp_text();  // ISO 8601 UTC，精确到秒

bool read_update_intent(const std::filesystem::path& data_dir, UpdateIntentRecord& out);
// 原子写入：先写 update-intent.json.tmp，再 rename 覆盖。
bool write_update_intent(const std::filesystem::path& data_dir, const UpdateIntentRecord& record,
                         std::string* error);
bool update_intent_state(const std::filesystem::path& data_dir, const std::string& state,
                         const std::string& detail, std::string* error);
void remove_update_intent(const std::filesystem::path& data_dir);

// 追加一行 JSON 到 update-timeline.jsonl。失败只影响留档，不影响更新主流程。
void append_update_timeline(const std::filesystem::path& data_dir, const std::string& event,
                            const std::string& detail);

// 清理更新前备份：只处理 app-*-pre-update-*.db，保留最近 keep 份。
void prune_update_backups(const std::filesystem::path& backup_dir, int keep);

// 更新开始前的数据库 checkpoint：把 WAL 全部写回主库并截断。
// 调用方必须先停止接单并 drain 在途请求。
void checkpoint_database(Db& db);

// 启动时的回滚恢复：在打开数据库之前调用。
//   - state=applying 且 from_build == current_build：用备份恢复，丢弃当前库另存为
//     rollback-<时间戳>.db；恢复失败时 ok=false，调用方应拒绝启动。
//   - state=applying 且 from_build != current_build：当前是更新目标版本。若
//     handoff_pending=true（relayup 正在等待新进程报告），必须保留标记，等探针
//     通过后再删除；否则按已提交清理。
//   - 其他状态：按需清理，不恢复。
struct UpdateRollbackOutcome {
  bool ok = true;
  bool restored = false;
  std::string message;
};
UpdateRollbackOutcome recover_pending_update(const std::filesystem::path& data_dir,
                                             const std::filesystem::path& database_path,
                                             const std::filesystem::path& backup_dir,
                                             int current_build, bool handoff_pending);

// 新版本在对外服务前执行的业务健康探针。
struct UpdateProbeResult {
  bool ok = false;
  std::string error;
};
UpdateProbeResult run_business_probe(Db& db, const std::filesystem::path& data_dir,
                                     int expected_schema);

}  // namespace xiaotu
