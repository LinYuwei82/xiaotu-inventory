#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/gen/customer_service.h"
#include "xiaotu/ids.h"
#include "xiaotu/migrations.h"
#include "xiaotu/report_service.h"
#include "report_test_support.h"

namespace xiaotu::test {

namespace {
using Snapshot = std::map<std::string, std::string>;

void append_fields(std::string& target, const std::vector<std::string>& fields) {
  for (std::size_t i = 0; i < fields.size(); ++i) {
    if (i > 0) target += "|";
    target += fields[i];
  }
}

std::string join_fields(const std::vector<std::string>& fields) {
  std::string text;
  append_fields(text, fields);
  return text;
}

class ReportSnapshot {
 public:
  ReportSnapshot(Db& db, test_support::ReportBundle& reports, const std::string& today,
                 const ReportFilter& purchase_filter)
      : db_(db), reports_(reports), today_(today), purchase_filter_(purchase_filter) {}

  Snapshot capture() {
    Snapshot out;
    add_aging(out);
    add_statements(out);
    add_dashboard(out);
    add_sales(out);
    add_purchases(out);
    return out;
  }

 private:
  void add(Snapshot& out, const std::string& key, const std::string& text) const {
    out[key] += text + "\n";
  }

  void add_aging(Snapshot& out) const {
    const std::string as_of = "2099-12-31";
    for (int direction : {1, -1}) {
      for (const std::string& day : {as_of, today_}) {
        for (const auto& row : reports_.finance.ar_ap_aging(direction, day)) {
          add(out, direction == 1 ? "aging_ar" : "aging_ap",
              join_fields({row.partner_key, row.partner_name, std::to_string(row.direction),
                           std::to_string(row.total_cents), std::to_string(row.not_due_cents),
                           std::to_string(row.d1_30_cents), std::to_string(row.d31_60_cents),
                           std::to_string(row.d61_90_cents), std::to_string(row.d90_plus_cents),
                           day}));
        }
      }
    }
  }

  void add_statements(Snapshot& out) const {
    std::vector<std::string> keys;
    db_.read([&](Conn& conn) {
      Stmt stmt(conn,
                "SELECT partner_key FROM ar_ap_entry"
                " UNION SELECT partner_key FROM settlement ORDER BY 1;");
      while (stmt.step()) keys.push_back(stmt.text(0));
    });
    for (const auto& key : keys) {
      for (int direction : {1, -1}) {
        const auto statement = reports_.finance.partner_statement(key, direction, "", "2099-12-31");
        add(out, "statement",
            join_fields({statement.partner_key, statement.partner_name,
                         std::to_string(statement.direction), statement.from, statement.to,
                         std::to_string(statement.opening_cents),
                         std::to_string(statement.increase_cents),
                         std::to_string(statement.decrease_cents),
                         std::to_string(statement.closing_cents),
                         std::to_string(statement.settle_net_cents),
                         std::to_string(statement.reverse_cents),
                         std::to_string(statement.reverse_count)}));
        for (const auto& line : statement.lines) {
          add(out, "statement",
              join_fields({line.date, line.kind, line.doc_no, line.doc_type, line.note,
                           line.is_reverse ? "1" : "0", line.reverses_no,
                           std::to_string(line.increase_cents),
                           std::to_string(line.decrease_cents),
                           std::to_string(line.balance_cents)}));
        }
      }
    }
  }

  void add_dashboard(Snapshot& out) const {
    const auto board = reports_.dashboard.dashboard(today_);
    add(out, "dashboard",
        join_fields({std::to_string(board.today_sales_cents),
                     std::to_string(board.today_return_cents),
                     std::to_string(board.today_cost_cents),
                     std::to_string(board.today_profit_cents),
                     std::to_string(board.month_sales_cents),
                     std::to_string(board.month_return_cents),
                     std::to_string(board.month_cost_cents),
                     std::to_string(board.month_profit_cents),
                     std::to_string(board.stock_value_cents)}));
    for (const auto& debtor : board.top_debtors) {
      add(out, "dashboard", join_fields({std::to_string(debtor.partner_id), debtor.name,
                                         std::to_string(debtor.outstanding_cents)}));
    }
  }

  void add_sales(Snapshot& out) const {
    ReportFilter filter;
    filter.from = filter.to = today_;
    for (const auto& row : reports_.sales.sales_detail(filter, "customer")) {
      add(out, "sales_detail",
          join_fields({row.date, row.doc_no, row.customer, row.salesperson, row.item_code,
                       row.item_name, row.spec, row.unit, std::to_string(row.qty),
                       std::to_string(row.price_cents), std::to_string(row.amount_cents),
                       std::to_string(row.cost_cents)}));
    }
    const auto totals = reports_.sales.sales_detail_totals(filter);
    add(out, "sales_detail_totals",
        join_fields({std::to_string(totals.rows), std::to_string(totals.qty),
                     std::to_string(totals.amount_cents), std::to_string(totals.cost_cents),
                     std::to_string(totals.profit_cents)}));
    for (const char* dimension : {"customer", "salesperson"}) {
      for (const auto& row : reports_.sales.sales_summary(filter, dimension)) {
        add(out, std::string("sales_summary_") + dimension,
            join_fields({std::to_string(row.group_id), row.name, std::to_string(row.orders),
                         std::to_string(row.customers), std::to_string(row.qty),
                         std::to_string(row.sales_cents), std::to_string(row.return_cents),
                         std::to_string(row.net_cents), std::to_string(row.cost_cents),
                         std::to_string(row.profit_cents)}));
      }
    }
  }

  void add_purchases(Snapshot& out) const {
    for (const auto& row : reports_.purchase.purchase_detail(purchase_filter_)) {
      add(out, "purchase_detail",
          join_fields({row.date, row.doc_no, row.kind, row.supplier,
                       std::to_string(row.partner_id), row.item_code, row.item_name, row.spec,
                       row.unit, row.warehouse_name, std::to_string(row.qty),
                       std::to_string(row.price_cents), std::to_string(row.amount_cents)}));
    }
    const auto totals = reports_.purchase.purchase_detail_totals(purchase_filter_);
    add(out, "purchase_detail_totals",
        join_fields({std::to_string(totals.rows), std::to_string(totals.qty),
                     std::to_string(totals.amount_cents)}));
    for (const auto& row : reports_.purchase.purchase_summary_by_supplier(purchase_filter_)) {
      add(out, "purchase_summary_supplier",
          join_fields({std::to_string(row.partner_id), row.supplier,
                        std::to_string(row.in_qty), std::to_string(row.in_amount_cents),
                        std::to_string(row.return_amount_cents), std::to_string(row.qty),
                        std::to_string(row.amount_cents),
                        std::to_string(row.avg_price_cents), row.has_inbound ? "1" : "0"}));
    }
    for (const auto& row : reports_.purchase.purchase_summary_by_item(purchase_filter_)) {
      add(out, "purchase_summary_item",
          join_fields({std::to_string(row.item_id), row.item_code, row.item_name, row.spec,
                       row.unit, std::to_string(row.in_qty),
                       std::to_string(row.in_amount_cents),
                       std::to_string(row.return_amount_cents), std::to_string(row.qty),
                       std::to_string(row.amount_cents),
                       std::to_string(row.avg_price_cents), row.has_inbound ? "1" : "0"}));
    }
    const auto supplier_totals = reports_.purchase.purchase_summary_totals(purchase_filter_);
    add(out, "purchase_summary_totals",
        join_fields({std::to_string(supplier_totals.in_qty),
                     std::to_string(supplier_totals.in_amount_cents),
                     std::to_string(supplier_totals.return_amount_cents),
                     std::to_string(supplier_totals.qty),
                     std::to_string(supplier_totals.amount_cents),
                     std::to_string(supplier_totals.avg_price_cents),
                     supplier_totals.has_inbound ? "1" : "0"}));
  }

  Db& db_;
  test_support::ReportBundle& reports_;
  const std::string& today_;
  const ReportFilter& purchase_filter_;
};

void prepare_legacy_rows(Db& db, const std::string& today, std::int64_t unmapped_id,
                         const std::string& unmapped_name) {
  db.write([&](Conn& conn) {
    xiaotu::exec_sql(conn, "UPDATE doc_header SET partner_id = 0"
              " WHERE doc_type IN ('SAL_OUT', 'SAL_RET');");
    xiaotu::exec_sql(conn, "UPDATE doc_header SET partner_id = 999999 WHERE doc_type = 'PUR_IN';");
    Stmt legacy(conn,
                "INSERT INTO doc_header (id, doc_no, doc_type, doc_date, warehouse_id,"
                " target_warehouse_id, partner_id, customer_id, customer, biz_category,"
                " status, order_status, total_qty, total_amount_cents, created_at,"
                " created_by, approved_at, approved_by, request_id)"
                " VALUES (?, 'RC-LEGACY-UNMAPPED', 'SAL_OUT', ?, 1, 0, 0, ?, ?, '',"
                " 'APPROVED', '', 0, 0, ?, 'test', ?, 'test', '');");
    legacy.bind(1, next_id()).bind(2, today).bind(3, unmapped_id).bind(4, unmapped_name)
        .bind(5, today + " 00:00:00").bind(6, today + " 00:00:00");
    legacy.run();
  });
}

std::int64_t count_rows(Db& db, const char* sql) {
  std::int64_t value = -1;
  db.read([&](Conn& conn) {
    Stmt stmt(conn, sql);
    if (stmt.step()) value = stmt.i64(0);
  });
  return value;
}

void compare_snapshots(const Snapshot& expected, const Snapshot& actual, int& failures,
                       const std::string& prefix) {
  const auto check = [&failures](bool condition, const std::string& label) {
    if (!condition) {
      std::fprintf(stderr, "FAIL: %s\n", label.c_str());
      ++failures;
    }
  };
  for (const auto& [section, text] : expected) {
    check(actual.count(section) == 1 && actual.at(section) == text, prefix + section);
  }
}

}  // namespace

// v36 回填验收：只填可映射的 partner_id=0 行，已有值不动，T:/无档案保持 0。
void check_partner_backfill(Db& db, test_support::ReportBundle& reports, const std::string& today,
                            const ReportFilter& purchase_filter, int& failures) {
  const auto check = [&failures](bool condition, const std::string& label) {
    if (!condition) {
      std::fprintf(stderr, "FAIL: %s\n", label.c_str());
      ++failures;
    }
  };
  gen::CustomerService legacy_customers(db);
  const auto unmapped = legacy_customers.create(
      gen::CustomerRow{.code = "RC-UNMAPPED", .name = "无档案客户"});
  prepare_legacy_rows(db, today, unmapped.id, unmapped.name);
  ReportSnapshot snapshot(db, reports, today, purchase_filter);
  const char* pending = "SELECT COUNT(*) FROM doc_header WHERE partner_id = 0 AND customer_id > 0;";
  const char* filled = "SELECT COUNT(*) FROM doc_header WHERE partner_id > 0 AND customer_id > 0;";
  check(count_rows(db, pending) == 3, "回填前应有 3 张可回填的客户单据（含 1 张无档案）");
  check(count_rows(db, filled) == 0, "回填前客户单据的 partner_id 应全为 0");
  const auto before = snapshot.capture();
  db.write([&](Conn& conn) { xiaotu::exec_sql(conn, xiaotu::partner_id_backfill_sql()); });
  const auto after = snapshot.capture();
  compare_snapshots(before, after, failures, "回填前后报表必须逐行一致：");
  check(after.size() == before.size(), "回填前后报表分组应完全相同");
  check(count_rows(db, pending) == 1, "只有无 partner 档案的客户单据应保持 0");
  check(count_rows(db, filled) == 2, "两张有档案的客户单据应回填 partner_id");
  check(count_rows(db, "SELECT COUNT(*) FROM doc_header"
                       " WHERE customer_id = 0 AND partner_id NOT IN (0, 999999);") == 0,
        "T:/无往来方单据与已有值都不应被改动");
  check(count_rows(db, "SELECT COUNT(*) FROM doc_header"
                       " WHERE customer_id > 0 AND partner_id > 0"
                       "   AND partner_id <> customer_id;") == 0,
        "客户单据应回填到 partner.id（与客户档案 id 相同）");
  db.write([&](Conn& conn) { xiaotu::exec_sql(conn, xiaotu::partner_id_backfill_sql()); });
  const auto again = snapshot.capture();
  compare_snapshots(after, again, failures, "重复回填后报表应保持不变：");
  check(count_rows(db, filled) == 2, "重复执行回填不应扩大回填范围");
}

}  // namespace xiaotu::test
