#include "masterdata/masterdata_internal.h"

#include <iterator>

#include "xiaotu/gen/customer_dao.h"

namespace xiaotu {
namespace {

constexpr const char* kItemColumns[] = {"商品编码", "商品名称", "规格", "计量单位",
                                        "分类路径", "条码",   "税率%", "启用"};
constexpr const char* kSupplierColumns[] = {"编码", "名称", "联系人", "电话",
                                            "税号", "地址", "启用"};
constexpr const char* kCustomerColumns[] = {"编码", "名称", "联系人", "电话", "税号",
                                            "信用额度（元）", "地址", "启用"};

using masterdata_internal::format_scaled_2;

std::unordered_map<std::int64_t, std::string> category_names(
    const masterdata_internal::CategoryLookup& categories) {
  std::unordered_map<std::int64_t, std::string> names;
  for (std::size_t i = 0; i < categories.rows.size(); ++i) {
    names.emplace(categories.rows[i].id, categories.names[i]);
  }
  return names;
}

std::unordered_map<std::int64_t, std::string> barcode_text(Db& db) {
  std::unordered_map<std::int64_t, std::string> result;
  for (const auto& record : masterdata_internal::load_items(db)) {
    if (record.barcodes.empty()) {
      result.emplace(record.row.id, record.row.barcode);
      continue;
    }
    std::string joined;
    for (std::size_t i = 0; i < record.barcodes.size(); ++i) {
      if (i != 0) joined += "|";
      joined += record.barcodes[i];
    }
    result.emplace(record.row.id, joined);
  }
  return result;
}

void export_items(Db& db, MasterExport& result) {
  const auto categories = masterdata_internal::load_categories(db);
  const auto category_by_id = category_names(categories);
  const auto barcode_by_item = barcode_text(db);
  gen::ItemDao dao(db);
  for (const auto& row : dao.list()) {
    const auto category = category_by_id.find(row.category_id);
    const auto barcodes = barcode_by_item.find(row.id);
    result.rows.push_back({row.code, row.name, row.spec, row.unit,
                           category == category_by_id.end() ? "" : category->second,
                           barcodes == barcode_by_item.end() ? row.barcode : barcodes->second,
                           format_scaled_2(row.tax_rate_bp), row.status ? "是" : "否"});
  }
}

void export_suppliers(Db& db, MasterExport& result) {
  gen::SupplierDao dao(db);
  for (const auto& row : dao.list()) {
    result.rows.push_back({row.code, row.name, row.contact, row.phone, row.tax_no, row.address,
                           row.status ? "是" : "否"});
  }
}

void export_customers(Db& db, MasterExport& result) {
  gen::CustomerDao dao(db);
  for (const auto& row : dao.list()) {
    result.rows.push_back({row.code, row.name, row.contact, row.phone, row.tax_no,
                           format_scaled_2(row.credit_limit_cents), row.address,
                           row.status ? "是" : "否"});
  }
}

}  // namespace

std::string master_key(MasterKind kind) {
  switch (kind) {
    case MasterKind::Item:
      return "item";
    case MasterKind::Supplier:
      return "supplier";
    case MasterKind::Customer:
      return "customer";
  }
  return "item";
}

std::string master_label(MasterKind kind) {
  switch (kind) {
    case MasterKind::Item:
      return "商品";
    case MasterKind::Supplier:
      return "供应商";
    case MasterKind::Customer:
      return "客户";
  }
  return "商品";
}

std::vector<std::string> master_columns(MasterKind kind) {
  if (kind == MasterKind::Item) {
    return std::vector<std::string>(std::begin(kItemColumns), std::end(kItemColumns));
  }
  if (kind == MasterKind::Supplier) {
    return std::vector<std::string>(std::begin(kSupplierColumns), std::end(kSupplierColumns));
  }
  return std::vector<std::string>(std::begin(kCustomerColumns), std::end(kCustomerColumns));
}

std::vector<std::string> master_required_columns(MasterKind kind) {
  if (kind == MasterKind::Item) return {"商品编码", "商品名称", "计量单位"};
  return {"编码", "名称"};
}

MasterExport export_master(Db& db, MasterKind kind) {
  MasterExport result;
  result.header = master_columns(kind);
  if (kind == MasterKind::Item) {
    export_items(db, result);
  } else if (kind == MasterKind::Supplier) {
    export_suppliers(db, result);
  } else {
    export_customers(db, result);
  }
  return result;
}

}  // namespace xiaotu
