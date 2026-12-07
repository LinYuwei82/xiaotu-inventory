#include "masterdata_routes_internal.h"

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "xiaotu/csv.h"
#include "xiaotu/error.h"
#include "xiaotu/http_guard.h"
#include "xiaotu/http_json.h"
#include "xiaotu/item_barcode.h"
#include "xiaotu/item_category.h"
#include "xiaotu/masterdata_io.h"
#include "xiaotu/opening_import.h"
#include "xiaotu/services.h"
#include "xiaotu/xlsx.h"

namespace xiaotu {
namespace {

struct MasterRoute {
  MasterKind kind;
  const char* base;      // /api/items
  const char* write;     // item.write
  const char* read;      // item.read
  const char* name;      // items（导出文件名）
  const char* sheet;     // 商品
};

constexpr MasterRoute kRoutes[] = {
    {MasterKind::Item, "/api/items", "item.write", "item.read", "items", "商品"},
    {MasterKind::Supplier, "/api/suppliers", "supplier.write", "supplier.read", "suppliers",
     "供应商"},
    {MasterKind::Customer, "/api/customers", "customer.write", "customer.read", "customers",
     "客户"},
};

}  // namespace

void register_masterdata_routes(httplib::Server& server, Services& services) {
  register_item_routes(server, services);
  register_category_routes(server, services);

  // 一商品多码：整体替换，第一项为主码并同步 item.barcode；空数组表示清空。
  server.Put(R"(/api/items/(\d+)/barcodes)",
             guard("item.write",
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     const std::int64_t id = parse_id(req.matches[1].str());
                     const auto body = json_body(req);
                     if (!body.contains("barcodes") || !body["barcodes"].is_array()) {
                       throw AppError("INVALID_INPUT", "barcodes 应为条码数组");
                     }
                     std::vector<std::string> codes;
                     for (const auto& value : body["barcodes"]) {
                       if (!value.is_string()) {
                         throw AppError("INVALID_INPUT", "barcodes 只能包含字符串");
                       }
                       codes.push_back(value.get<std::string>());
                     }
                     replace_item_barcodes(services.db, id, codes);
                     nlohmann::json result = nlohmann::json::array();
                     for (const auto& row : item_barcodes(services.db, id)) {
                       result.push_back(
                           nlohmann::json{{"barcode", row.barcode}, {"primary", row.primary}});
                     }
                     json_ok(res, nlohmann::json{{"barcodes", result}});
                   }));

  for (const auto& route : kRoutes) {
    const std::string base = route.base;
    const MasterKind kind = route.kind;
    const std::string sheet = route.sheet;
    const std::string name = route.name;

    server.Post(base + "/import",
                guard(route.write, [&services, kind](const httplib::Request& req,
                                                     httplib::Response& res) {
                  const ImportReport report =
                      import_master(services.db, kind, req.body, import_filename(req),
                                    services.effective_backup_dir());
                  if (!report.ok()) {
                    res.status = 400;
                    res.set_content(import_json(report).dump(), "application/json; charset=utf-8");
                    return;
                  }
                  json_ok(res, import_json(report));
                }));

    server.Get(base + "/export",
               guard(route.read, [&services, kind, sheet, name](const httplib::Request& req,
                                                                httplib::Response& res) {
                 const MasterExport table = export_master(services.db, kind);
                 const bool csv =
                     req.has_param("format") && req.get_param_value("format") == "csv";
                 if (csv) {
                   send_csv(res, name + "-" + date_stamp() + ".csv", build_csv(table));
                   return;
                 }
                 send_xlsx(res, name + "-" + date_stamp() + ".xlsx",
                           build_xlsx(sheet, table));
               }));

    server.Get(base + "/template",
               guard(route.read, [&services, kind, sheet](const httplib::Request&,
                                                          httplib::Response& res) {
                 MasterExport table;
                 table.header = master_columns(kind);
                 send_xlsx(res, master_key(kind) + "-import-template.xlsx",
                           build_xlsx(sheet, table));
               }));
  }

  register_opening_routes(server, services);
}

}  // namespace xiaotu
