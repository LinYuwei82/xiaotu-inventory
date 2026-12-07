#pragma once

#include <cstdint>
#include <string>
#include <tuple>
#include <vector>

#include "report_test_support.h"
#include "test_support.h"
#include "xiaotu/document.h"
#include "xiaotu/error.h"
#include "xiaotu/finance_service.h"
#include "xiaotu/gen/customer_service.h"
#include "xiaotu/gen/employee_service.h"
#include "xiaotu/gen/item_service.h"
#include "xiaotu/gen/supplier_service.h"
#include "xiaotu/gen/unit_service.h"
#include "xiaotu/gen/warehouse_service.h"
#include "xiaotu/report_service.h"
#include "xiaotu/settlement_service.h"
#include "xiaotu/stock_service.h"

namespace xiaotu::test_core {

using xiaotu::test_support::check;
using xiaotu::test_support::q;

struct Fixture {
  explicit Fixture(xiaotu::Db& database)
      : db(database),
        items(db),
        warehouses(db),
        suppliers(db),
        customers(db),
        units(db),
        employees(db),
        documents(db),
        stock(db),
        finance(db),
        settlements(db),
        reports(db) {}

  xiaotu::Db& db;
  xiaotu::gen::ItemService items;
  xiaotu::gen::WarehouseService warehouses;
  xiaotu::gen::SupplierService suppliers;
  xiaotu::gen::CustomerService customers;
  xiaotu::gen::UnitService units;
  xiaotu::gen::EmployeeService employees;
  xiaotu::DocumentEngine documents;
  xiaotu::StockService stock;
  xiaotu::FinanceService finance;
  xiaotu::SettlementService settlements;
  xiaotu::test_support::ReportBundle reports;

  const std::string today = xiaotu::test_support::today();
  const std::string month_start = xiaotu::test_support::month_start();
  const std::string today_ymd = xiaotu::test_support::today_ymd();
};

// 共享主库的阶段上下文。每个阶段显式接收同一 Fixture，不使用全局业务状态。
struct MainFixture : Fixture {
  explicit MainFixture(xiaotu::Db& database) : Fixture(database) {
    warehouse_list = warehouses.list();
  }

  std::vector<xiaotu::gen::WarehouseRow> warehouse_list;

  std::int64_t warehouse_id() const { return warehouse_list.at(0).id; }

  xiaotu::StockBalanceRow balance_of(std::int64_t item_id) {
    return balance_in("主仓库", item_id);
  }

  xiaotu::StockBalanceRow balance_in(const std::string& warehouse_name,
                                     std::int64_t item_id) {
    for (const auto& row : stock.balances()) {
      if (row.item_id == item_id && row.warehouse_name == warehouse_name) return row;
    }
    return {};
  }

  xiaotu::ArApRow entry_of(const std::string& partner_key, std::int64_t doc_id) const {
    for (const auto& row : finance.entries(1, partner_key)) {
      if (row.doc_id == doc_id) return row;
    }
    throw xiaotu::AppError("TEST", "找不到往来记录");
  }

  xiaotu::SettlementRow make_settlement(
      int direction, const std::string& partner_key, std::int64_t amount,
      std::vector<xiaotu::AllocationInput> allocations, const std::string& note) {
    xiaotu::SettlementCreateInput input;
    input.direction = direction;
    input.partner_key = partner_key;
    input.amount_cents = amount;
    input.account_id = 1;
    input.method = "CASH";
    input.settled_on = today;
    input.note = note;
    input.allocations = std::move(allocations);
    return settlements.create(input);
  }

  std::string customer_key_for(std::int64_t customer_id) const {
    return "C:" + std::to_string(customer_id);
  }

  // 大多数订单/库存阶段需要一张已审核入库单；数量与单价由各场景显式指定。
  xiaotu::DocumentEngine::Created make_doc(const std::string& doc_type,
                                           std::int64_t item_id, std::int64_t quantity,
                                           std::int64_t price_cents,
                                           const std::string& partner = "测试往来单位") {
    xiaotu::DocInput doc;
    doc.doc_type = doc_type;
    doc.warehouse_id = warehouse_id();
    doc.doc_date = today;
    doc.partner = partner;
    doc.lines.push_back(xiaotu::DocLineInput{
        .item_id = item_id, .qty = quantity, .price_cents = price_cents});
    return documents.save_and_approve(doc);
  }
};

}  // namespace xiaotu::test_core
