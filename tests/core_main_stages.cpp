#include "core_stage.h"

namespace xiaotu::test_core {

void run_all_core_stages(MainFixture& fixture, SharedState& shared, const fs::path& dir) {
  stage_users_permissions(fixture, shared);
  stage_items_categories_sales(fixture, shared);
  stage_purchase_weighted_cost(fixture, shared);
  stage_batch_expiry_seams(fixture, shared);
  stage_transfer_stocktake(fixture, shared);
  stage_decimal_quantities(fixture, shared);
  stage_supplier_archive(fixture, shared);
  stage_measurement_units(fixture, shared);
  stage_customer_finance(fixture, shared);
  stage_settlement_allocation(fixture, shared);
  stage_core_reports(fixture, shared);
  stage_purchase_reports(fixture, shared);
  stage_returns_drafts(fixture, shared);
  stage_document_remarks(fixture, shared);
  stage_fund_balances_aging(fixture, shared);
  stage_partner_preview(fixture, shared);
  stage_archive_cleanup(fixture, shared);
  stage_audit_log(fixture, shared);
  stage_cost_adjustment(fixture, shared);
  stage_print_templates(fixture, shared);
  stage_print_layout(fixture, shared);
  stage_sales_orders(fixture, shared);
  stage_purchase_orders(fixture, shared);
  stage_other_documents(fixture, shared);
  stage_concurrency(fixture, shared);
  stage_cost_recalc(fixture, shared);
  stage_reverse_negative_settings(fixture, shared);
  stage_credit_limits(fixture, shared);
  stage_document_idempotency(fixture, shared);
  stage_backup_restore(fixture, shared);
  stage_v28_partner_migration(dir);
  stage_document_list(dir);
  stage_zero_amount(dir);
  stage_baseline_schema(dir);
  stage_legacy_v12(dir);
  stage_h2_order_credit(fixture, shared);
  stage_h3_merge_credit(fixture, shared);
  stage_d2_cycle_credit(fixture, shared);
  stage_d4_cost_recalc(dir);
  stage_d5_settlement_number(dir);
}

}  // namespace xiaotu::test_core
