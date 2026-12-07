#pragma once

#include <httplib.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <tuple>
#include <utility>

#include <nlohmann/json.hpp>

#include "test_support.h"
#include "xiaotu/audit.h"
#include "xiaotu/db.h"
#include "xiaotu/document.h"
#include "xiaotu/http_server.h"
#include "xiaotu/migrations.h"
#include "xiaotu/permissions.h"
#include "xiaotu/qty.h"
#include "xiaotu/services.h"
#include "xiaotu/xlsx_reader.h"

namespace xiaotu::test_api {

namespace fs = std::filesystem;

inline void check(bool condition, const std::string& message) {
  xiaotu::test_support::check(condition, message);
}

std::string session_cookie(const httplib::Result& result);
std::string body_field(const httplib::Result& result, const char* key);
std::pair<long long, std::string> post_without_content_length(int port,
                                                              const std::string& path);
std::int64_t audit_count(xiaotu::Db& db, const std::string& action,
                         const std::string& entity = {},
                         const std::string& detail_prefix = {});
void open_database(const fs::path& dir);
fs::path prepare_database_dir(const fs::path& dir);
std::string scalar_text(xiaotu::Db& db, const std::string& sql);
void clear_must_change(xiaotu::Db& db, std::int64_t id);

struct ApiContext {
  fs::path dir;
  xiaotu::Db db;
  xiaotu::Services services;
  std::unique_ptr<xiaotu::HttpServer> http;
  int port = 0;
  std::unique_ptr<httplib::Client> client;
  bool community = false;

  ApiContext(const fs::path& data_dir, const std::string& local_token, bool network);
};

struct ApiState {
  nlohmann::json item_body = nlohmann::json::object();
};

void stage_health(ApiContext&, ApiState&);
void stage_backup_health(ApiContext&, ApiState&);
void stage_login_backup(ApiContext&, ApiState&);
void stage_lockout_password(ApiContext&, ApiState&);
void stage_items_barcodes(ApiContext&, ApiState&);
void stage_invalid_export(ApiContext&, ApiState&);
void stage_export_stream(ApiContext&, ApiState&);
void stage_export_columns(ApiContext&, ApiState&);
void stage_document_list(ApiContext&, ApiState&);
void stage_quantity_validation(ApiContext&, ApiState&);
void stage_document_remarks(ApiContext&, ApiState&);
void stage_request_audit(ApiContext&, ApiState&);
void stage_edition_quota(ApiContext&, ApiState&);
void stage_settings(ApiContext&, ApiState&);
void stage_cost_basis(ApiContext&, ApiState&);
void stage_purchase_report(ApiContext&, ApiState&);
void stage_print_company(ApiContext&, ApiState&);
void stage_diagnostics(ApiContext&, ApiState&);
void stage_proxy_origin(ApiContext&, ApiState&);
void run_local_mode(const fs::path& dir);

}  // namespace xiaotu::test_api
