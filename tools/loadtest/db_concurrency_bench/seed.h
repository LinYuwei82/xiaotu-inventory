// 模板库种子数据；全部初始化仍在同一个 BEGIN IMMEDIATE 事务内。
#pragma once

#include <chrono>
#include <cstdio>
#include <cstdint>
#include <iostream>
#include <string>

#include "xiaotu/db.h"
#include "xiaotu/migrations.h"

#include "common.h"
#include "options.h"

namespace db_bench {

inline void seed_items(xiaotu::Conn& conn, const Options& options, const std::string& stamp) {
  for (int index = 0; index < options.items; ++index) {
    const std::int64_t item_id = kItemIdBase + index;
    {
      xiaotu::Stmt stmt(conn,
                        "INSERT INTO item (id, code, name, spec, unit, status, is_deleted,"
                        " created_at, created_by, updated_at, updated_by, unit_id,"
                        " category_id, tax_rate_bp, barcode) VALUES (?, ?, ?, '', '千克',"
                        " 1, 0, ?, 'bench', ?, 'bench', 7, 0, 0, '');");
      stmt.bind(1, item_id)
          .bind(2, "BENCH-" + std::to_string(index))
          .bind(3, "压测商品 " + std::to_string(index))
          .bind(4, stamp)
          .bind(5, stamp)
          .run();
    }
    {
      xiaotu::Stmt stmt(conn,
                        "INSERT INTO stock_balance (warehouse_id, item_id, qty,"
                        " amount_cents, updated_at) VALUES (?, ?, ?, ?, ?);");
      stmt.bind(1, static_cast<std::int64_t>(kDefaultWarehouse))
          .bind(2, item_id)
          .bind(3, kSeedBalanceQty)
          .bind(4, kSeedBalanceAmount)
          .bind(5, stamp)
          .run();
    }
  }
}

inline void seed_customer(xiaotu::Conn& conn, const std::string& stamp) {
  {
    xiaotu::Stmt stmt(conn,
                      "INSERT INTO customer (id, code, name, contact, phone, address,"
                      " status, is_deleted, created_at, created_by, updated_at,"
                      " updated_by, tax_no, credit_limit_cents)"
                      " VALUES (?, 'BENCH-CUS', '压测客户', '', '', '', 1, 0, ?, 'bench',"
                      " ?, 'bench', '', 0);");
    stmt.bind(1, kCustomerArchiveId).bind(2, stamp).bind(3, stamp).run();
  }
  {
    xiaotu::Stmt stmt(conn,
                      "INSERT INTO partner (id, code, name, contact, phone, address,"
                      " tax_no, is_customer, is_supplier, credit_limit_cents, credit_days,"
                      " merged_into, status, is_deleted, created_at, created_by,"
                      " updated_at, updated_by, origin)"
                      " VALUES (?, 'BENCH-CUS', '压测客户', '', '', '', '', 1, 0, 0, 0, 0,"
                      " 1, 0, ?, 'bench', ?, 'bench', 'MANUAL');");
    stmt.bind(1, kCustomerPartnerId).bind(2, stamp).bind(3, stamp).run();
  }
  {
    xiaotu::Stmt stmt(conn,
                      "INSERT INTO partner_legacy_map (side, legacy_id, partner_id,"
                      " legacy_code, partner_code, created_at)"
                      " VALUES ('customer', ?, ?, 'BENCH-CUS', 'BENCH-CUS', ?);");
    stmt.bind(1, kCustomerArchiveId).bind(2, kCustomerPartnerId).bind(3, stamp).run();
  }
}

inline void seed_supplier(xiaotu::Conn& conn, const std::string& stamp) {
  {
    xiaotu::Stmt stmt(conn,
                      "INSERT INTO supplier (id, code, name, contact, phone, address,"
                      " status, is_deleted, created_at, created_by, updated_at,"
                      " updated_by, tax_no)"
                      " VALUES (?, 'BENCH-SUP', '压测供应商', '', '', '', 1, 0, ?, 'bench',"
                      " ?, 'bench', '');");
    stmt.bind(1, kSupplierArchiveId).bind(2, stamp).bind(3, stamp).run();
  }
  {
    xiaotu::Stmt stmt(conn,
                      "INSERT INTO partner (id, code, name, contact, phone, address,"
                      " tax_no, is_customer, is_supplier, credit_limit_cents, credit_days,"
                      " merged_into, status, is_deleted, created_at, created_by,"
                      " updated_at, updated_by, origin)"
                      " VALUES (?, 'BENCH-SUP', '压测供应商', '', '', '', '', 0, 1, 0, 0, 0,"
                      " 1, 0, ?, 'bench', ?, 'bench', 'MANUAL');");
    stmt.bind(1, kSupplierPartnerId).bind(2, stamp).bind(3, stamp).run();
  }
}

inline void seed_documents(xiaotu::Conn& conn, const Options& options,
                           const std::string& stamp, const std::string& today) {
  for (int index = 0; index < options.seed_docs; ++index) {
    char doc_no[32];
    std::snprintf(doc_no, sizeof(doc_no), "SEED%08d", index);
    xiaotu::Stmt stmt(conn,
                      "INSERT INTO doc_header (id, doc_no, doc_type, doc_date,"
                      " warehouse_id, customer, status, total_qty, total_amount_cents,"
                      " created_at, approved_at, partner_id, customer_id)"
                      " VALUES (?, ?, 'SAL_OUT', ?, ?, '压测客户', 'APPROVED', ?, ?, ?,"
                      " ?, ?, ?);");
    stmt.bind(1, next_id())
        .bind(2, doc_no)
        .bind(3, today)
        .bind(4, static_cast<std::int64_t>(kDefaultWarehouse))
        .bind(5, kLineQty)
        .bind(6, kLinePriceCents)
        .bind(7, stamp)
        .bind(8, stamp)
        .bind(9, kCustomerPartnerId)
        .bind(10, kCustomerArchiveId)
        .run();
  }
}

inline void seed_all(xiaotu::Conn& conn, const Options& options, const std::string& stamp,
                     const std::string& today) {
  seed_items(conn, options, stamp);
  seed_customer(conn, stamp);
  seed_supplier(conn, stamp);
  if (options.seed_docs > 0) seed_documents(conn, options, stamp, today);
}

inline void rollback_quietly(xiaotu::Conn& conn) {
  try {
    xiaotu::exec_sql(conn, "ROLLBACK;");
  } catch (...) {
  }
}

inline void seed_database(xiaotu::Db& db, const Options& options) {
  const std::string stamp = xiaotu::now_text();
  const std::string today = xiaotu::today_text();
  db.write_raw([&](xiaotu::Conn& conn) {
    xiaotu::exec_sql(conn, "BEGIN IMMEDIATE;");
    try {
      seed_all(conn, options, stamp, today);
      xiaotu::exec_sql(conn, "COMMIT;");
    } catch (...) {
      rollback_quietly(conn);
      throw;
    }
  });
}

inline void seed_template(const fs::path& template_path, const Options& options) {
  xiaotu::Db db(template_path, 4, std::chrono::seconds(10));
  xiaotu::migrate(db);
  seed_database(db, options);
  std::cout << "种子完成: " << db.durability_text() << "\n";
}

}  // namespace db_bench
