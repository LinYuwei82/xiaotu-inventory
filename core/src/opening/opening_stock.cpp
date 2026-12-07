#include "opening/opening_internal.h"

#include "xiaotu/audit.h"
#include "xiaotu/qty.h"

namespace xiaotu::opening_internal {
namespace {

struct StockValidation {
  std::vector<OpeningIssue> issues;
  std::vector<StockBatch> batches;
};

void reject_blocker(StockValidation& result, const std::string& blocker) {
  if (!blocker.empty()) {
    reject(result.issues, 1, "库存期初", blocker + "；如需重来请清空数据目录重建后再导入");
  }
}

bool valid_stock_refs(const SheetRow& row, const std::string& warehouse_code,
                      const std::string& item_code,
                      const std::unordered_map<std::string, WarehouseRef>& warehouses,
                      const std::unordered_map<std::string, ItemRef>& items,
                      std::unordered_map<std::string, WarehouseRef>::const_iterator& warehouse,
                      std::unordered_map<std::string, ItemRef>::const_iterator& item,
                      StockValidation& result) {
  warehouse = warehouses.find(warehouse_code);
  if (warehouse == warehouses.end()) {
    reject(result.issues, row.number, "仓库编码", "仓库不存在或已删除：" + warehouse_code);
    return false;
  }
  item = items.find(item_code);
  if (item == items.end()) {
    reject(result.issues, row.number, "商品编码", "商品不存在或已删除：" + item_code);
    return false;
  }
  return true;
}

bool valid_stock_values(const SheetRow& row, const std::string& qty_text,
                        const std::string& price_text, const ItemRef& item, Qty& qty,
                        std::int64_t& price, StockValidation& result) {
  const auto parsed = parse_qty(qty_text);
  if (!parsed.has_value() || *parsed <= 0) {
    reject(result.issues, row.number, "数量", "应为大于 0 的数量，最多 4 位小数");
    return false;
  }
  if (!qty_fits_decimals(*parsed, item.decimals)) {
    reject(result.issues, row.number, "数量", "数量精度超出该商品计量单位的小数位");
    return false;
  }
  qty = *parsed;
  if (price_text.empty()) {
    reject(result.issues, row.number, "成本单价（元）", "成本单价必填，不能用 0 代替");
    return false;
  }
  // 期初成本必须真实：0 元单价与「不能用 0 代替」的口径一致直接拒绝，
  // 零成本商品请走其他入库（赠品），不占用期初导入。
  if (!parse_signed_money(price_text, &price) || price <= 0) {
    reject(result.issues, row.number, "成本单价（元）",
           "应为大于 0 的金额，最多两位小数；零成本商品请走其他入库（赠品）");
    return false;
  }
  return true;
}

void append_stock_line(std::int64_t warehouse_id, const DocLineInput& line,
                       StockValidation& result) {
  for (auto& batch : result.batches) {
    if (batch.first == warehouse_id) {
      batch.second.push_back(line);
      return;
    }
  }
  result.batches.push_back({warehouse_id, {line}});
}

void validate_stock_row(const SheetRow& sheet_row, const ColumnMap& columns,
                        const std::unordered_map<std::string, WarehouseRef>& warehouses,
                        const std::unordered_map<std::string, ItemRef>& items,
                        std::unordered_map<std::string, int>& seen, StockValidation& result) {
  const std::string warehouse_code = trimmed(columns.cell(sheet_row, "仓库编码"));
  const std::string item_code = trimmed(columns.cell(sheet_row, "商品编码"));
  const std::string qty_text = trimmed(columns.cell(sheet_row, "数量"));
  const std::string price_text = trimmed(columns.cell(sheet_row, "成本单价（元）"));
  std::unordered_map<std::string, WarehouseRef>::const_iterator warehouse;
  std::unordered_map<std::string, ItemRef>::const_iterator item;
  if (!valid_stock_refs(sheet_row, warehouse_code, item_code, warehouses, items, warehouse, item,
                        result)) {
    return;
  }
  Qty qty = 0;
  std::int64_t price = 0;
  if (!valid_stock_values(sheet_row, qty_text, price_text, item->second, qty, price, result)) {
    return;
  }
  const std::string key = std::to_string(warehouse->second.id) + ":" + item_code;
  if (const auto duplicate = seen.find(key); duplicate != seen.end()) {
    reject(result.issues, sheet_row.number, "商品编码",
           "同一仓库同一商品与第 " + std::to_string(duplicate->second) + " 行重复");
    return;
  }
  seen.emplace(key, sheet_row.number);
  append_stock_line(warehouse->second.id,
                    DocLineInput{.item_id = item->second.id, .qty = qty, .price_cents = price},
                    result);
}

StockValidation validate_stock(Db& db, const SheetTable& table, const ColumnMap& columns) {
  StockValidation result;
  std::unordered_map<std::string, int> seen;
  db.read([&](Conn& conn) {
    const std::string blocker = business_blocker(conn, OpeningKind::Stock);
    reject_blocker(result, blocker);
    if (!blocker.empty()) return;
    const auto warehouses = load_warehouses(conn);
    const auto items = load_items(conn);
    for (const auto& sheet_row : table.rows) {
      validate_stock_row(sheet_row, columns, warehouses, items, seen, result);
    }
  });
  return result;
}

void approve_stock_batches(Db& db, const std::vector<StockBatch>& batches,
                           OpeningReport& report) {
  const std::string doc_date = today_text();
  DocumentEngine engine(db);
  for (const auto& batch : batches) {
    DocInput input;
    input.doc_type = "OTH_IN";
    input.warehouse_id = batch.first;
    input.doc_date = doc_date;
    input.partner = "期初导入";
    input.biz_category = "OPENING";
    input.lines = batch.second;
    const auto created = engine.save_and_approve(input);
    report.doc_nos.push_back(created.doc_no);
    report.inserted += static_cast<int>(batch.second.size());
  }
}

void audit_stock_import(Db& db, std::string_view filename, const OpeningReport& report) {
  const std::string name = default_filename(filename, "库存期初.xlsx");
  db.write([&](Conn& conn) {
    audit_write(conn, "import", "opening_stock", 0, name,
                "库存期初导入 " + std::to_string(report.inserted) + " 行，生成 " +
                    std::to_string(report.doc_nos.size()) + " 张期初入库单");
  });
}

}  // namespace

OpeningReport import_stock(Db& db, const SheetTable& table, const ColumnMap& columns,
                           std::string_view filename,
                           const std::filesystem::path& backup_dir) {
  OpeningReport report;
  auto validated = validate_stock(db, table, columns);
  if (!validated.issues.empty()) {
    report.issues = std::move(validated.issues);
    return report;
  }
  report.backup = backup_before_import(db, OpeningKind::Stock, backup_dir);
  approve_stock_batches(db, validated.batches, report);
  audit_stock_import(db, filename, report);
  return report;
}

}  // namespace xiaotu::opening_internal
