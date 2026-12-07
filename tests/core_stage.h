#pragma once

#include <filesystem>

#include "core_test_common.h"

namespace xiaotu::test_core {

struct SharedState {
  xiaotu::gen::ItemRow item;
  xiaotu::gen::ItemRow categorized;
  xiaotu::gen::ItemRow purchased;
  xiaotu::gen::ItemRow decimal_item;
  xiaotu::gen::ItemRow supplier_item;
  xiaotu::gen::ItemRow bottled;
  xiaotu::gen::ItemRow sales_item;
  xiaotu::gen::ItemRow report_item;
  xiaotu::gen::ItemRow only_return;
  xiaotu::gen::ItemRow higher_return;
  xiaotu::gen::ItemRow equal_qty;
  xiaotu::gen::ItemRow returned;
  xiaotu::gen::ItemRow sales_returned;
  xiaotu::gen::ItemRow draft_item;
  xiaotu::gen::ItemRow ordered;
  xiaotu::gen::SupplierRow supplier;
  xiaotu::gen::SupplierRow edge_supplier;
  xiaotu::gen::SupplierRow edge_stock_supplier;
  xiaotu::gen::CustomerRow customer;
  std::string customer_key;
  xiaotu::SettlementRow first_settlement;
};

namespace fs = std::filesystem;

void stage_random_tokens();
void stage_db_pool_timeouts(const fs::path& dir);
void stage_durable_transactions(const fs::path& dir);
void stage_empty_partner_migration(xiaotu::Db& db);
void stage_migration_chain(const fs::path& dir);

void stage_users_permissions(MainFixture&, SharedState&);
void stage_items_categories_sales(MainFixture&, SharedState&);
void stage_purchase_weighted_cost(MainFixture&, SharedState&);
void stage_batch_expiry_seams(MainFixture&, SharedState&);
void stage_transfer_stocktake(MainFixture&, SharedState&);
void stage_decimal_quantities(MainFixture&, SharedState&);
void stage_supplier_archive(MainFixture&, SharedState&);
void stage_measurement_units(MainFixture&, SharedState&);
void stage_customer_finance(MainFixture&, SharedState&);
void stage_settlement_allocation(MainFixture&, SharedState&);
void stage_core_reports(MainFixture&, SharedState&);
void stage_purchase_reports(MainFixture&, SharedState&);
void stage_returns_drafts(MainFixture&, SharedState&);
void stage_document_remarks(MainFixture&, SharedState&);
void stage_fund_balances_aging(MainFixture&, SharedState&);
void stage_partner_preview(MainFixture&, SharedState&);
void stage_archive_cleanup(MainFixture&, SharedState&);
void stage_audit_log(MainFixture&, SharedState&);
void stage_cost_adjustment(MainFixture&, SharedState&);
void stage_print_templates(MainFixture&, SharedState&);
void stage_print_layout(MainFixture&, SharedState&);
void stage_sales_orders(MainFixture&, SharedState&);
void stage_purchase_orders(MainFixture&, SharedState&);
void stage_other_documents(MainFixture&, SharedState&);
void stage_concurrency(MainFixture&, SharedState&);
void stage_cost_recalc(MainFixture&, SharedState&);
void stage_reverse_negative_settings(MainFixture&, SharedState&);
void stage_credit_limits(MainFixture&, SharedState&);
void stage_document_idempotency(MainFixture&, SharedState&);
void stage_backup_restore(MainFixture&, SharedState&);
void stage_h2_order_credit(MainFixture&, SharedState&);
void stage_h3_merge_credit(MainFixture&, SharedState&);
void stage_d2_cycle_credit(MainFixture&, SharedState&);
void stage_v28_partner_migration(const fs::path& dir);
void stage_document_list(const fs::path& dir);
void stage_zero_amount(const fs::path& dir);
void stage_baseline_schema(const fs::path& dir);
void stage_legacy_v12(const fs::path& dir);
void stage_d4_cost_recalc(const fs::path& dir);
void stage_d5_settlement_number(const fs::path& dir);

}  // namespace xiaotu::test_core
