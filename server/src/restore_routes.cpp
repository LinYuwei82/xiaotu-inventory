#include <httplib.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "xiaotu/backup.h"
#include "xiaotu/context.h"
#include "xiaotu/http_guard.h"
#include "xiaotu/http_json.h"
#include "xiaotu/http_server.h"
#include "xiaotu/restore_wizard.h"
#include "xiaotu/services.h"

namespace xiaotu {
namespace {

// 恢复只接受备份目录内的文件名：拒绝路径分隔符与 . / ..，避免调到任意文件。
bool safe_backup_name(const std::string& name) {
  if (name.empty() || name == "." || name == "..") {
    return false;
  }
  if (name.find('/') != std::string::npos || name.find('\\') != std::string::npos) {
    return false;
  }
  return std::filesystem::path(name).filename().string() == name;
}

nlohmann::json backup_list_json(const std::vector<BackupFileInfo>& items, bool dir_is_custom) {
  nlohmann::json rows = nlohmann::json::array();
  for (const auto& item : items) {
    rows.push_back({{"file", item.file},
                    {"bytes", item.bytes},
                    {"modified_at", item.modified_at},
                    {"schema_version", item.schema_version},
                    {"readable", item.readable},
                    {"error", item.error.empty() ? nlohmann::json(nullptr)
                                                 : nlohmann::json(item.error)}});
  }
  return nlohmann::json{
      {"ok", true}, {"rows", rows}, {"count", rows.size()}, {"dir_is_custom", dir_is_custom}};
}

nlohmann::json inspection_json(const std::string& file, const BackupInspection& inspection) {
  return nlohmann::json{
      {"ok", inspection.ok},
      {"file", file},
      {"bytes", inspection.bytes},
      {"modified_at", inspection.modified_at},
      {"schema_version", inspection.schema_version},
      {"current_schema_version", inspection.current_schema_version},
      {"compatible", inspection.compatible},
      {"will_migrate", inspection.will_migrate},
      {"is_app_database", inspection.is_app_database},
      {"integrity_ok", inspection.integrity_ok},
      {"error", inspection.ok
                    ? nlohmann::json(nullptr)
                    : nlohmann::json{{"code", inspection.error_code},
                                     {"message", inspection.error_message}}}};
}

nlohmann::json restore_result_json(const std::optional<RestoreOutcome>& outcome) {
  if (!outcome) {
    return nlohmann::json{{"ok", true}, {"result", nullptr}};
  }
  return nlohmann::json{
      {"ok", true},
      {"result",
       {{"ran", outcome->ran},
        {"ok", outcome->ok},
        {"file", outcome->file},
        {"at", outcome->at},
        {"schema_version", outcome->schema_version},
        {"safety_backup", outcome->safety_backup},
        {"error_code", outcome->error_code.empty() ? nlohmann::json(nullptr)
                                                   : nlohmann::json(outcome->error_code)},
        {"error_message", outcome->error_message}}}};
}

void respond_restore_precheck(const std::filesystem::path& backup_dir,
                              const nlohmann::json& body, httplib::Response& res) {
  const std::string file = body.value("file", std::string{});
  if (!safe_backup_name(file)) {
    json_error(res, 400, "INVALID_FILE_NAME", "备份文件名不合法");
    return;
  }
  json_ok(res, inspection_json(file, inspect_backup(backup_dir / file)));
}

struct RestoreRequestError {
  int status = 0;
  std::string code;
  std::string message;
};

nlohmann::json restore_apply_json(const std::string& file) {
  return nlohmann::json{
      {"ok", true},
      {"state", "restarting"},
      {"file", file},
      {"message", "已进入维护状态，程序即将退出；重新打开后将完成恢复并显示结果"}};
}

// 校验二次确认、文件名与备份可用性，通过后落请求文件；失败时填充 HTTP 错误。
bool build_restore_request(const std::filesystem::path& backup_dir, const ServerInfo& info,
                           const nlohmann::json& body, RestoreRequestInfo& request,
                           RestoreRequestError& error) {
  if (!body.value("confirm", false)) {
    error = {400, "RESTORE_CONFIRM_REQUIRED", "恢复数据库需要二次确认"};
    return false;
  }
  const std::string file = body.value("file", std::string{});
  if (!safe_backup_name(file)) {
    error = {400, "INVALID_FILE_NAME", "备份文件名不合法"};
    return false;
  }
  const std::filesystem::path backup = backup_dir / file;
  const BackupInspection inspection = inspect_backup(backup);
  if (!inspection.ok) {
    error = {409, inspection.error_code, inspection.error_message};
    return false;
  }
  request.file = file;
  request.source = std::filesystem::absolute(backup).string();
  request.actor = current_context().user;
  request.origin = "网页向导";
  request.requested_at = now_text();
  std::string write_error;
  if (!write_restore_request(info.data_dir, request, write_error)) {
    error = {500, "RESTORE_REQUEST_FAILED", write_error};
    return false;
  }
  return true;
}

}  // namespace

void HttpServer::register_restore_routes() {
  // 恢复向导：列出备份 → 预检查 → 二次确认后落请求并优雅退出。
  // 真正的替换在下次启动、打开数据库之前复用 restore_database 完成，
  // 避免与运行中的连接和 WAL 冲突；失败由 restore_database 回滚。
  server_->Get("/api/restore/backups",
               guard("setting.read", [this](const httplib::Request&, httplib::Response& res) {
                 json_ok(res, backup_list_json(list_backups(services_.effective_backup_dir()),
                                               info_.backup_dir_custom));
               }));

  server_->Post("/api/restore/precheck",
                guard("setting.read", [this](const httplib::Request& req,
                                             httplib::Response& res) {
                  respond_restore_precheck(services_.effective_backup_dir(), json_body(req), res);
                }));

  server_->Post("/api/restore/apply",
                guard("setting.write", [this](const httplib::Request& req,
                                              httplib::Response& res) {
                  if (current_context().role != "admin") {
                    json_error(res, 403, "FORBIDDEN", "仅管理员可执行恢复");
                    return;
                  }
                  const nlohmann::json body = json_body(req);
                  RestoreRequestInfo request;
                  RestoreRequestError error;
                  if (!build_restore_request(services_.effective_backup_dir(), info_, body,
                                             request, error)) {
                    json_error(res, error.status, error.code, error.message);
                    return;
                  }
                  // 先进入维护态再返回响应：之后的写请求一律 503。
                  maintenance_ = true;
                  if (!shutdown_started_.exchange(true)) {
                    shutdown_thread_ = std::thread([this] {
                      std::this_thread::sleep_for(std::chrono::milliseconds(300));
                      server_->stop();
                    });
                  }
                  json_ok(res, restore_apply_json(request.file));
                }));

  server_->Get("/api/restore/result",
               guard("setting.read", [this](const httplib::Request&, httplib::Response& res) {
                 json_ok(res, restore_result_json(read_restore_result(info_.data_dir)));
               }));

  server_->Post("/api/restore/result/clear",
                guard("setting.write", [this](const httplib::Request&,
                                              httplib::Response& res) {
                  if (current_context().role != "admin") {
                    json_error(res, 403, "FORBIDDEN", "仅管理员可清理恢复结果");
                    return;
                  }
                  clear_restore_result(info_.data_dir);
                  json_ok(res, nlohmann::json{{"ok", true}});
                }));
}

}  // namespace xiaotu
