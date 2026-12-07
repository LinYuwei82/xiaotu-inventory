#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <httplib.h>
#include <nlohmann/json.hpp>

#include "xiaotu/document.h"
#include "xiaotu/qty.h"
#include "xiaotu/services.h"

namespace xiaotu::document_route_detail {

void require_doc_audit(const std::string& doc_type);
Qty parse_qty_field(const nlohmann::json& value);
nlohmann::json summary_to_json(const DocSummary& summary);
nlohmann::json detail_to_json(const DocDetail& detail);
std::int64_t request_version(const httplib::Request& req);
DocInput input_from_json(const nlohmann::json& body);
std::string export_yuan(std::int64_t cents);
std::string rate_text(std::int64_t bp);
void append_csv_row(std::string& out, const std::vector<std::string>& fields);
bool has_list_filter(const httplib::Request& req);
std::string param_or_empty(const httplib::Request& req, const char* name);
std::int64_t parse_int_param(const httplib::Request& req, const char* name,
                             std::int64_t fallback);
std::int64_t parse_yuan_cents(const std::string& raw);
DocListQuery build_list_query(const httplib::Request& req, std::string doc_type);

}  // namespace xiaotu::document_route_detail

namespace xiaotu {
void register_document_query_routes(httplib::Server& server, Services& services);
void register_document_command_routes(httplib::Server& server, Services& services);
void register_document_conversion_routes(httplib::Server& server, Services& services);
}  // namespace xiaotu
