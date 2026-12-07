#include "masterdata_routes_internal.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "xiaotu/http_guard.h"
#include "xiaotu/http_json.h"
#include "xiaotu/item_barcode.h"
#include "xiaotu/item_category.h"

namespace xiaotu {

void register_category_routes(httplib::Server& server, Services& services) {
  server.Get("/api/item-categories",
             guard("item.read",
                   [&services](const httplib::Request&, httplib::Response& res) {
                     ItemCategoryService categories(services.db);
                     const auto rows = categories.list();
                     const auto names = category_names(rows);
                     nlohmann::json list = nlohmann::json::array();
                     for (std::size_t i = 0; i < rows.size(); ++i) {
                       list.push_back(category_json(rows[i], names[i]));
                     }
                     json_ok(res, list);
                   }));

  server.Post("/api/item-categories",
              guard("item.write",
                    [&services](const httplib::Request& req, httplib::Response& res) {
                      const auto body = json_body(req);
                      ItemCategoryService categories(services.db);
                      const auto row = categories.create(
                          body.value("parent_id", std::int64_t{0}),
                          body.value("name", std::string{}),
                          body.value("sort_order", std::int64_t{0}),
                          body.value("status", true));
                      const auto rows = categories.list();
                      const auto names = category_names(rows);
                      for (std::size_t i = 0; i < rows.size(); ++i) {
                        if (rows[i].id == row.id) {
                          json_ok(res, category_json(rows[i], names[i]));
                          return;
                        }
                      }
                      json_ok(res, category_json(row, row.name));
                    }));

  server.Put(R"(/api/item-categories/(\d+))",
             guard("item.write",
                   [&services](const httplib::Request& req, httplib::Response& res) {
                     const std::int64_t id = parse_id(req.matches[1].str());
                     const auto body = json_body(req);
                     ItemCategoryService categories(services.db);
                     categories.update(id, body.value("parent_id", std::int64_t{0}),
                                       body.value("name", std::string{}),
                                       body.value("sort_order", std::int64_t{0}),
                                       body.value("status", true));
                     const auto rows = categories.list();
                     const auto names = category_names(rows);
                     for (std::size_t i = 0; i < rows.size(); ++i) {
                       if (rows[i].id == id) {
                         json_ok(res, category_json(rows[i], names[i]));
                         return;
                       }
                     }
                     json_ok(res, nlohmann::json{{"id", id}});
                   }));

  server.Delete(R"(/api/item-categories/(\d+))",
                guard("item.write",
                      [&services](const httplib::Request& req, httplib::Response& res) {
                        const std::int64_t id = parse_id(req.matches[1].str());
                        ItemCategoryService categories(services.db);
                        categories.remove(id);
                        json_ok(res, nlohmann::json{{"ok", true}});
                      }));

}

}  // namespace xiaotu
