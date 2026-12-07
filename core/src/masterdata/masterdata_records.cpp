#include "masterdata/masterdata_internal.h"

#include <utility>

namespace xiaotu::masterdata_internal {

std::vector<ItemRecord> load_items(Db& db) {
  std::vector<ItemRecord> records;
  db.read([&](Conn& conn) {
    Stmt stmt(conn,
              "SELECT id, code, name, spec, unit, unit_id, status, is_deleted,"
              " category_id, tax_rate_bp, barcode FROM item ORDER BY code;");
    while (stmt.step()) {
      ItemRecord record;
      record.row.id = stmt.i64(0);
      record.row.code = stmt.text(1);
      record.row.name = stmt.text(2);
      record.row.spec = stmt.text(3);
      record.row.unit = stmt.text(4);
      record.row.unit_id = stmt.i64(5);
      record.row.status = stmt.i64(6) != 0;
      record.deleted = stmt.i64(7) != 0;
      record.row.category_id = stmt.i64(8);
      record.row.tax_rate_bp = stmt.i64(9);
      record.row.barcode = stmt.text(10);
      records.push_back(std::move(record));
    }
    std::unordered_map<std::int64_t, std::vector<std::string>> codes;
    Stmt barcode_stmt(conn,
                      "SELECT item_id, barcode FROM item_barcode"
                      " ORDER BY item_id, is_primary DESC, id;");
    while (barcode_stmt.step()) {
      codes[barcode_stmt.i64(0)].push_back(barcode_stmt.text(1));
    }
    for (auto& record : records) {
      const auto found = codes.find(record.row.id);
      if (found != codes.end()) record.barcodes = found->second;
    }
  });
  return records;
}

std::vector<PartnerRecord> load_partners(Db& db, const char* table, bool with_credit) {
  std::vector<PartnerRecord> records;
  db.read([&](Conn& conn) {
    // 客户额度以 partner 为准，导出也读 partner；没有 partner 时回落到镜像。
    const std::string sql =
        with_credit
            ? "SELECT c.id, c.code, c.name, c.contact, c.phone, c.address, c.status,"
              " c.is_deleted, c.tax_no,"
              " COALESCE(p.credit_limit_cents, c.credit_limit_cents)"
              " FROM customer c LEFT JOIN partner p ON p.id = c.id AND p.is_customer = 1"
              " ORDER BY c.code;"
            : "SELECT id, code, name, contact, phone, address, status, is_deleted, tax_no" +
                  std::string(" FROM ") + table + " ORDER BY code;";
    Stmt stmt(conn, sql);
    while (stmt.step()) {
      PartnerRecord record;
      record.row.id = stmt.i64(0);
      record.row.code = stmt.text(1);
      record.row.name = stmt.text(2);
      record.row.contact = stmt.text(3);
      record.row.phone = stmt.text(4);
      record.row.address = stmt.text(5);
      record.row.status = stmt.i64(6) != 0;
      record.deleted = stmt.i64(7) != 0;
      record.tax_no = stmt.text(8);
      record.row.tax_no = record.tax_no;
      if (with_credit) record.credit_limit_cents = stmt.i64(9);
      records.push_back(std::move(record));
    }
  });
  return records;
}

std::string UnitLookup::resolve(const std::string& text, std::int64_t* id) const {
  const auto by_name_it = by_name.find(text);
  if (by_name_it != by_name.end()) {
    if (by_name_it->second.size() > 1) return "单位名称不唯一，请改为填写单位编码";
    const auto& unit = units[by_name_it->second.front()];
    *id = unit.id;
    return {};
  }
  const auto by_code_it = by_code.find(text);
  if (by_code_it != by_code.end()) {
    if (by_code_it->second.size() > 1) return "单位编码不唯一";
    const auto& unit = units[by_code_it->second.front()];
    *id = unit.id;
    return {};
  }
  return "单位「" + text + "」不存在";
}

UnitLookup load_units(Db& db) {
  UnitLookup lookup;
  gen::UnitDao dao(db);
  lookup.units = dao.list();
  for (std::size_t i = 0; i < lookup.units.size(); ++i) {
    lookup.by_name[lookup.units[i].name].push_back(i);
    lookup.by_code[lookup.units[i].code].push_back(i);
  }
  return lookup;
}

std::string CategoryLookup::resolve(const std::string& text, std::int64_t* id) const {
  const auto it = by_name.find(text);
  if (it == by_name.end()) {
    return "分类路径「" + text + "」不存在，请先在商品分类中建好";
  }
  *id = it->second;
  return {};
}

CategoryLookup load_categories(Db& db) {
  CategoryLookup lookup;
  ItemCategoryService service(db);
  lookup.rows = service.list();
  lookup.names.resize(lookup.rows.size());
  for (std::size_t i = 0; i < lookup.rows.size(); ++i) {
    std::string name = lookup.rows[i].name;
    const std::string& path = lookup.rows[i].path;
    const std::size_t last = path.find_last_of('/', path.size() - 2);
    if (last != std::string::npos && last != 0) {
      const std::string parent_path = path.substr(0, last + 1);
      for (std::size_t j = 0; j < i; ++j) {
        if (lookup.rows[j].path == parent_path) {
          name = lookup.names[j] + "/" + lookup.rows[i].name;
          break;
        }
      }
    }
    lookup.names[i] = name;
    lookup.by_name.emplace(name, lookup.rows[i].id);
  }
  return lookup;
}

}  // namespace xiaotu::masterdata_internal
