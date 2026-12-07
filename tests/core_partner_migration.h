#pragma once

#include "core_stage.h"
#include "report_test_support.h"

namespace xiaotu::test_core {

struct V28Context {
  const fs::path& dir;
  xiaotu::Db mig;
  xiaotu::gen::CustomerService mig_customers;
  xiaotu::gen::SupplierService mig_suppliers;
  xiaotu::test_support::ReportBundle mig_reports;
  xiaotu::FinanceService mig_finance;
  xiaotu::SettlementService mig_settlements;

  xiaotu::gen::CustomerRow cust_a;
  xiaotu::gen::CustomerRow cust_b;
  xiaotu::gen::SupplierRow sup_a;
  xiaotu::gen::SupplierRow sup_b;
  std::int64_t customer_max = 0;
  std::int64_t supplier_partner = 0;
  std::int64_t both_partner = 0;
  std::int64_t sup_b_partner = 0;
  std::int64_t auto_partner = 0;
  std::int64_t manual_partner = 0;
  std::string cust_key;
  std::string sup_key;
  std::string cust_p_key;
  std::string sup_p_key;
  std::string both_p_key;
  decltype(std::declval<xiaotu::FinanceReportService&>().ar_ap_aging(0, kToday)) aging_all;

  explicit V28Context(const fs::path& root)
      : dir(root), mig(dir / "v28-migrate.db", 2),
        mig_customers(mig),
        mig_suppliers(mig),
        mig_reports(mig),
        mig_finance(mig),
        mig_settlements(mig) {}
};

void v28_rollback_and_seed(V28Context& c);
void v28_migrate_and_verify(V28Context& c);
void v28_partner_keys(V28Context& c);
void v28_aging_and_settlement(V28Context& c);
void v28_origins(V28Context& c);
void v28_supplier_merge(V28Context& c);
void v28_customer_merge(V28Context& c);
void v28_undo_and_blocked_undo(V28Context& c);

}  // namespace xiaotu::test_core
