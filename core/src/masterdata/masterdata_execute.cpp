#include "masterdata/masterdata_internal.h"

#include <string>

#include "xiaotu/audit.h"
#include "xiaotu/backup.h"
#include "xiaotu/customer_service.h"
#include "xiaotu/error.h"
#include "xiaotu/item_barcode.h"

namespace xiaotu::masterdata_internal {
namespace {

gen::CustomerRow as_customer(const gen::SupplierRow& source) {
  gen::CustomerRow row;
  row.id = source.id;
  row.code = source.code;
  row.name = source.name;
  row.contact = source.contact;
  row.phone = source.phone;
  row.tax_no = source.tax_no;
  row.address = source.address;
  row.status = source.status;
  return row;
}

void apply_item_fields(const ItemPlan& plan, gen::ItemRow& row) {
  if (plan.has_name) row.name = plan.name;
  if (plan.has_spec) row.spec = plan.spec;
  if (plan.has_unit) {
    row.unit_id = plan.unit_id;
    row.unit = plan.unit_name;
  }
  if (plan.has_category) row.category_id = plan.category_id;
  if (plan.has_barcode) row.barcode = plan.barcodes.front();
  if (plan.has_tax) row.tax_rate_bp = plan.tax_rate_bp;
  if (plan.has_status) row.status = plan.status;
}

void write_item(Conn& conn, const ItemPlan& plan, ImportOutcome& outcome) {
  gen::ItemRow row;
  if (plan.current != nullptr) {
    row = *plan.current;
  } else {
    row.code = plan.code;
    row.status = true;
  }
  row.code = plan.code;
  apply_item_fields(plan, row);
  if (plan.current != nullptr) {
    gen::ItemDao::update(conn, row);
    ++outcome.updated;
  } else {
    gen::ItemDao::insert(conn, row);
    ++outcome.inserted;
  }
  // 条码单元非空才整体替换；空单元保持原有条码不动。
  if (plan.has_barcode) replace_item_barcodes(conn, row.id, plan.barcodes);
}

void write_supplier(Conn& conn, gen::SupplierRow& row, bool updating,
                    ImportOutcome& outcome) {
  if (updating) {
    gen::SupplierDao::update(conn, row);
    ++outcome.updated;
  } else {
    gen::SupplierDao::insert(conn, row);
    ++outcome.inserted;
  }
}

void write_customer(Conn& conn, const gen::SupplierRow& source, const PartnerPlan& plan,
                    bool updating, ImportOutcome& outcome) {
  gen::CustomerRow customer = as_customer(source);
  customer.credit_limit_cents = plan.has_credit ? plan.credit_limit_cents
                                                : plan.current_credit_limit_cents;
  if (updating) {
    gen::CustomerDao::update(conn, customer);
  } else {
    gen::CustomerDao::insert(conn, customer);
  }
  // 额度单一写入点：partner 为主，customer 行只做镜像（上面已按 partner 值回填）。
  set_customer_credit_limit(conn, customer.id, customer.credit_limit_cents);
  if (updating) {
    ++outcome.updated;
  } else {
    ++outcome.inserted;
  }
}

gen::SupplierRow partner_row(const PartnerPlan& plan) {
  gen::SupplierRow row;
  if (plan.current != nullptr) {
    row = *plan.current;
  } else {
    row.code = plan.code;
    row.status = true;
  }
  row.code = plan.code;
  if (plan.has_name) row.name = plan.name;
  if (plan.has_contact) row.contact = plan.contact;
  if (plan.has_phone) row.phone = plan.phone;
  if (plan.has_tax_no) row.tax_no = plan.tax_no;
  if (plan.has_address) row.address = plan.address;
  if (plan.has_status) row.status = plan.status;
  return row;
}

std::string import_summary(const ImportOutcome& outcome) {
  return "批量导入新增 " + std::to_string(outcome.inserted) + " 条，更新 " +
         std::to_string(outcome.updated) + " 条";
}

}  // namespace

std::string backup_before_import(Db& db, MasterKind kind,
                                 const std::filesystem::path& backup_dir) {
  try {
    const std::filesystem::path directory =
        backup_dir.empty() ? db.file().parent_path() / "backups" : backup_dir;
    return backup_database(db, directory, "pre-import-" + master_key(kind)).path.filename().string();
  } catch (const AppError& error) {
    if (error.code() == "BACKUP_DIR_UNWRITABLE") {
      throw AppError("BACKUP_DIR_UNWRITABLE",
                     "导入前自动备份失败，已中止：" + std::string(error.what()));
    }
    throw AppError("BACKUP_FAILED", "导入前自动备份失败，已中止：" + std::string(error.what()));
  } catch (const std::exception& error) {
    throw AppError("BACKUP_FAILED", "导入前自动备份失败，已中止：" + std::string(error.what()));
  }
}

void execute_item_import(Db& db, const std::vector<ItemPlan>& plans,
                         std::string_view filename, ImportOutcome& outcome) {
  const std::string name = safe_filename(filename);
  db.write([&](Conn& conn) {
    for (const auto& plan : plans) write_item(conn, plan, outcome);
    audit_write(conn, "import", "item", 0, name, import_summary(outcome));
  });
}

void execute_partner_import(Db& db, MasterKind kind, const std::vector<PartnerPlan>& plans,
                            std::string_view filename, ImportOutcome& outcome) {
  const bool supplier = kind == MasterKind::Supplier;
  const char* table_name = supplier ? "supplier" : "customer";
  const std::string name = safe_filename(filename);
  db.write([&](Conn& conn) {
    for (const auto& plan : plans) {
      gen::SupplierRow row = partner_row(plan);
      const bool updating = plan.current != nullptr;
      if (supplier) {
        write_supplier(conn, row, updating, outcome);
      } else {
        write_customer(conn, row, plan, updating, outcome);
      }
    }
    audit_write(conn, "import", table_name, 0, name, import_summary(outcome));
  });
}

}  // namespace xiaotu::masterdata_internal
