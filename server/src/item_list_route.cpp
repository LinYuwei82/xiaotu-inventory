#include "masterdata_routes_internal.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "xiaotu/http_guard.h"
#include "xiaotu/http_json.h"
#include "xiaotu/item_category.h"

namespace xiaotu {
namespace {

struct ItemListSql {
  std::string sql =
      "SELECT i.id, i.code, i.name, i.spec, i.unit, i.unit_id,"
      " i.category_id, COALESCE(c.name, ''), i.tax_rate_bp, i.barcode,"
      " i.status FROM item i"
      " LEFT JOIN item_category c ON c.id = i.category_id"
      " WHERE i.is_deleted = 0";
  std::vector<std::string> bindings;
  bool empty_result = false;
};

std::vector<std::int64_t> category_filter(const httplib::Request& req,
                                          ItemCategoryService& categories,
                                          bool* empty_result) {
  std::vector<std::int64_t> ids;
  if (!req.has_param("category_id")) return ids;
  const std::int64_t category_id = param_int(req, "category_id", 0);
  const bool include_children = param_int(req, "include_children", 1) != 0;
  if (category_id > 0 && include_children) {
    ids = categories.subtree_ids(category_id);
    *empty_result = ids.empty();
  } else {
    ids.push_back(category_id);
  }
  return ids;
}

void append_category_sql(ItemListSql& query, const std::vector<std::int64_t>& ids) {
  if (ids.empty()) return;
  if (ids.size() == 1) {
    query.sql += " AND i.category_id = " + std::to_string(ids.front());
    return;
  }
  query.sql += " AND i.category_id IN (";
  for (std::size_t i = 0; i < ids.size(); ++i) {
    if (i != 0) query.sql += ", ";
    query.sql += std::to_string(ids[i]);
  }
  query.sql += ")";
}

void append_barcode_sql(const httplib::Request& req, ItemListSql& query) {
  if (req.has_param("barcode")) {
    const std::string barcode = req.get_param_value("barcode");
    if (barcode.empty()) {
      query.empty_result = true;
      return;
    }
    query.sql +=
        " AND (i.barcode = ? OR EXISTS (SELECT 1 FROM item_barcode b"
        " WHERE b.item_id = i.id AND b.barcode = ?))";
    query.bindings.push_back(barcode);
    query.bindings.push_back(barcode);
  }
  if (!req.has_param("q")) return;
  query.sql +=
      " AND (i.code LIKE ? ESCAPE '\\' OR i.name LIKE ? ESCAPE '\\'"
      " OR i.barcode LIKE ? ESCAPE '\\'"
      " OR EXISTS (SELECT 1 FROM item_barcode b WHERE b.item_id = i.id"
      " AND b.barcode LIKE ? ESCAPE '\\'))";
  const std::string pattern = like_pattern(req.get_param_value("q"));
  query.bindings.insert(query.bindings.end(), 4, pattern);
}

ItemListSql build_item_list_sql(const httplib::Request& req, Services& services) {
  ItemListSql query;
  ItemCategoryService categories(services.db);
  const auto category_ids = category_filter(req, categories, &query.empty_result);
  if (query.empty_result) return query;
  append_category_sql(query, category_ids);
  append_barcode_sql(req, query);
  return query;
}

nlohmann::json read_item_rows(Conn& conn, const ItemListSql& query,
                              std::vector<std::int64_t>& item_ids) {
  Stmt stmt(conn, query.sql + " ORDER BY i.code;");
  for (std::size_t i = 0; i < query.bindings.size(); ++i) {
    stmt.bind(static_cast<std::int64_t>(i + 1), query.bindings[i]);
  }
  nlohmann::json list = nlohmann::json::array();
  while (stmt.step()) {
    item_ids.push_back(stmt.i64(0));
    list.push_back(nlohmann::json{
        {"id", stmt.i64(0)},
        {"code", stmt.text(1)},
        {"name", stmt.text(2)},
        {"spec", stmt.text(3)},
        {"unit", stmt.text(4)},
        {"unit_id", stmt.i64(5)},
        {"category_id", stmt.i64(6)},
        {"category_name", stmt.text(7)},
        {"tax_rate_bp", stmt.i64(8)},
        {"barcode", stmt.text(9)},
        {"status", stmt.i64(10) != 0},
        {"barcodes", nlohmann::json::array()},
    });
  }
  return list;
}

void attach_item_barcodes(Services& services, const std::vector<std::int64_t>& item_ids,
                          nlohmann::json& list) {
  if (item_ids.empty()) return;
  std::string ids;
  std::unordered_map<std::int64_t, std::size_t> index_of;
  for (std::size_t i = 0; i < item_ids.size(); ++i) {
    if (i != 0) ids += ", ";
    ids += std::to_string(item_ids[i]);
    index_of.emplace(item_ids[i], i);
  }
  // 主码在前，其余按录入顺序；列表页与编辑表单共用。
  services.db.read([&](Conn& conn) {
    Stmt stmt(conn,
              "SELECT item_id, barcode FROM item_barcode WHERE item_id IN (" + ids +
                  ") ORDER BY item_id, is_primary DESC, id;");
    while (stmt.step()) {
      const auto it = index_of.find(stmt.i64(0));
      if (it != index_of.end()) list[it->second]["barcodes"].push_back(stmt.text(1));
    }
  });
}

}  // namespace

void register_item_list_route(httplib::Server& server, Services& services) {
  server.Get("/api/items",
             guard("item.read", [&services](const httplib::Request& req,
                                           httplib::Response& res) {
               const ItemListSql query = build_item_list_sql(req, services);
               if (query.empty_result) {
                 json_ok(res, nlohmann::json::array());
                 return;
               }
               std::vector<std::int64_t> item_ids;
               nlohmann::json list;
               services.db.read([&](Conn& conn) { list = read_item_rows(conn, query, item_ids); });
               attach_item_barcodes(services, item_ids, list);
               json_ok(res, list);
             }));
}

}  // namespace xiaotu
