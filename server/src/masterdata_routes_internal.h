#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <httplib.h>
#include <nlohmann/json.hpp>

#include "xiaotu/item_category.h"
#include "xiaotu/masterdata_io.h"
#include "xiaotu/opening_import.h"
#include "xiaotu/services.h"

namespace xiaotu {

void send_xlsx(httplib::Response& res, const std::string& filename, const std::string& body);
void send_csv(httplib::Response& res, const std::string& filename, const std::string& body);
std::string date_stamp();
std::string import_filename(const httplib::Request& req);
nlohmann::json import_json(const ImportReport& report);
std::string build_csv(const MasterExport& table);
std::string build_xlsx(const std::string& sheet_name, const MasterExport& table);
std::int64_t param_int(const httplib::Request& req, const char* name, std::int64_t fallback);
std::string like_pattern(const std::string& value);
nlohmann::json category_json(const ItemCategoryRow& row, const std::string& full_name);
std::vector<std::string> category_names(const std::vector<ItemCategoryRow>& rows);

void register_item_routes(httplib::Server& server, Services& services);
void register_category_routes(httplib::Server& server, Services& services);
void register_opening_routes(httplib::Server& server, Services& services);

}  // namespace xiaotu
