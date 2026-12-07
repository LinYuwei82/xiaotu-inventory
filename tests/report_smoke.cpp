#include <filesystem>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/document.h"
#include "xiaotu/gen/customer_service.h"
#include "xiaotu/gen/employee_service.h"
#include "xiaotu/gen/item_service.h"
#include "xiaotu/migrations.h"
#include "xiaotu/qty.h"
#include "xiaotu/report_service.h"
#include "xiaotu/xlsx.h"
#include "xiaotu/xlsx_reader.h"
#include "report_test_support.h"

namespace {
int failures = 0;
void check(bool condition, const std::string& label) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", label.c_str());
    ++failures;
  }
}
}  // namespace

namespace xiaotu::test {
void check_partner_backfill(Db& db, test_support::ReportBundle& reports, const std::string& today,
                            const ReportFilter& purchase_filter, int& failures);
}

struct ReportContext {
  xiaotu::Db db;
  xiaotu::gen::ItemRow item;
  xiaotu::gen::CustomerRow customer;
  xiaotu::gen::EmployeeRow person;
  std::string today = xiaotu::today_text();
  xiaotu::DocumentEngine engine{db};
  xiaotu::test_support::ReportBundle reports{db};
  xiaotu::ReportFilter filter;
  xiaotu::ReportFilter purchase_filter;
  explicit ReportContext(const std::filesystem::path& dir) : db(dir / "app.db") {
    xiaotu::migrate(db);
    xiaotu::gen::ItemService items(db);
    item = items.create(xiaotu::gen::ItemRow{.code = "R001", .name = "报表商品"});
    xiaotu::gen::CustomerService customers(db);
    customer = customers.create(
        xiaotu::gen::CustomerRow{.code = "RC", .name = "报表客户", .credit_limit_cents = 0});
    xiaotu::gen::EmployeeService employees(db);
    person = employees.create(xiaotu::gen::EmployeeRow{.code = "RE", .name = "业务员甲"});
    filter.from = filter.to = today;
    purchase_filter.from = purchase_filter.to = today;
  }
};

static void seed_sales(ReportContext& c) {
  xiaotu::DocInput opening;
  opening.doc_type = "OTH_IN";
  opening.warehouse_id = 1;
  opening.doc_date = c.today;
  opening.partner = "期初";
  opening.lines.push_back(xiaotu::DocLineInput{
      .item_id = c.item.id, .qty = xiaotu::qty_from_int(10), .price_cents = 1000});
  c.engine.save_and_approve(opening);
  auto sale = [&](const char* type, std::int64_t qty) {
    xiaotu::DocInput input;
    input.doc_type = type;
    input.warehouse_id = 1;
    input.doc_date = c.today;
    input.partner_id = c.customer.id;
    input.partner = c.customer.name;
    input.salesperson_id = c.person.id;
    input.lines.push_back(xiaotu::DocLineInput{
        .item_id = c.item.id, .qty = qty, .price_cents = 2000});
    return c.engine.save_and_approve(input);
  };
  sale("SAL_OUT", xiaotu::qty_from_int(4));
  sale("SAL_RET", xiaotu::qty_from_int(1));
}

static void check_sales_summaries(ReportContext& c) {
  const auto by_customer = c.reports.sales.sales_summary(c.filter, "customer");
  check(by_customer.size() == 1, "客户维度应只有 1 组");
  if (!by_customer.empty()) {
    const auto& row = by_customer.front();
    check(row.name == "报表客户" && row.orders == 2, "客户分组名称与单数应正确");
    check(row.qty == xiaotu::qty_from_int(3), "净数量应为 3");
    check(row.sales_cents == 8000 && row.return_cents == 2000 && row.net_cents == 6000,
          "销售额 80.00 / 退货 20.00 / 净额 60.00");
    check(row.cost_cents == 3000 && row.profit_cents == 3000,
          "净成本 30.00、毛利 30.00（实际 cost=" + std::to_string(row.cost_cents) +
              " profit=" + std::to_string(row.profit_cents) + "）");
  }
  const auto by_salesperson = c.reports.sales.sales_summary(c.filter, "salesperson");
  check(by_salesperson.size() == 1 && by_salesperson.front().name == "业务员甲" &&
            by_salesperson.front().customers == 1,
        "业务员维度应带客户数 1");
  check(by_salesperson.front().profit_cents == 3000, "业务员维度毛利应一致");
}

static void check_sales_detail_rows(const std::vector<xiaotu::SalesDetailRow>& detail) {
  const xiaotu::SalesDetailRow* out_row = nullptr;
  const xiaotu::SalesDetailRow* return_row = nullptr;
  for (const auto& row : detail) {
    if (row.qty > 0) out_row = &row;
    if (row.qty < 0) return_row = &row;
  }
  check(out_row != nullptr && out_row->price_cents == 2000 &&
            out_row->amount_cents == 8000 && out_row->cost_cents == 4000,
        "出库行单价为正、金额与成本正确");
  check(return_row != nullptr && return_row->qty == -xiaotu::qty_from_int(1) &&
            return_row->price_cents == 2000 && return_row->amount_cents == -2000 &&
            return_row->cost_cents == -1000,
        "退货行数量与金额为负、单价仍为正、成本按移动加权冲回");
}

static void check_sales_detail_totals(ReportContext& c) {
  const auto totals = c.reports.sales.sales_detail_totals(c.filter);
  check(totals.rows == 2 && totals.qty == xiaotu::qty_from_int(3) &&
            totals.amount_cents == 6000 && totals.cost_cents == 3000 &&
            totals.profit_cents == 3000,
        "明细合计应按全量口径");
}

static void check_sales_detail_stream(ReportContext& c, std::size_t expected) {
  std::vector<xiaotu::SalesDetailRow> streamed;
  const bool completed = c.reports.sales.stream_sales_detail(
      c.filter, [&](const xiaotu::SalesDetailRow& row) {
        streamed.push_back(row);
        return true;
      });
  check(completed && streamed.size() == expected,
        "流式销售明细行数应与一次性取数一致");
}

static void check_sales_details(ReportContext& c) {
  const auto detail = c.reports.sales.sales_detail(c.filter, "customer");
  check(detail.size() == 2, "明细应有出库与退货两行");
  check_sales_detail_rows(detail);
  check_sales_detail_totals(c);
  check_sales_detail_stream(c, detail.size());
}

static void check_dashboard_and_ledger(ReportContext& c) {
  const auto dashboard = c.reports.dashboard.dashboard(c.today);
  check(dashboard.today_sales_cents == 8000 && dashboard.today_return_cents == 2000 &&
            dashboard.today_profit_cents == 3000,
        "看板今日销售额与毛利");
  check(dashboard.stock_value_cents == 7000,
        "库存总额应为 7 个 × 10.00 = 70.00（实际 " +
            std::to_string(dashboard.stock_value_cents) + "）");
  check(!dashboard.top_debtors.empty() && dashboard.top_debtors.front().name == "报表客户" &&
            dashboard.top_debtors.front().outstanding_cents == 6000,
        "欠款 Top N 应按未核销应收");
  check(dashboard.month_start == c.today.substr(0, 7) + "-01", "本月起点应为自然月 1 号");
  xiaotu::ReportFilter page = c.filter;
  page.limit = 1;
  page.offset = 1;
  check(c.reports.stock.stock_ledger(page).size() == 1, "分页每页 1 行应只返回 1 行");
  check(c.reports.stock.stock_ledger_totals(c.filter).rows == 3, "库存流水共 3 条");
  std::vector<xiaotu::LedgerDetailRow> streamed;
  const bool completed = c.reports.stock.stream_stock_ledger(
      c.filter, [&](const xiaotu::LedgerDetailRow& row) {
        streamed.push_back(row);
        return true;
      });
  check(completed && streamed.size() == 3,
        "流式库存流水应返回全部 3 条（实际 " + std::to_string(streamed.size()) + "）");
  std::size_t stopped_after = 0;
  c.reports.stock.stream_stock_ledger(c.filter, [&](const xiaotu::LedgerDetailRow&) {
    ++stopped_after;
    return false;
  });
  check(stopped_after == 1, "流式回调返回 false 应立即停止");
}

static void check_purchase_reports(ReportContext& c) {
  auto purchase = [&](const char* type, std::int64_t qty) {
    xiaotu::DocInput input;
    input.doc_type = type;
    input.warehouse_id = 1;
    input.doc_date = c.today;
    input.partner = "报表供应商";
    input.lines.push_back(xiaotu::DocLineInput{
        .item_id = c.item.id, .qty = qty, .price_cents = 500});
    return c.engine.save_and_approve(input);
  };
  purchase("PUR_IN", xiaotu::qty_from_int(10));
  purchase("PUR_RET", xiaotu::qty_from_int(2));
  const auto rows = c.reports.purchase.purchase_detail(c.purchase_filter);
  check(rows.size() == 2, "采购明细应有入库与退货两行");
  const auto totals = c.reports.purchase.purchase_detail_totals(c.purchase_filter);
  check(totals.rows == 2 && totals.qty == xiaotu::qty_from_int(8) && totals.amount_cents == 4000,
        "采购合计应为净数量 8、净金额 40.00");
  std::vector<xiaotu::PurchaseDetailRow> streamed;
  const bool completed = c.reports.purchase.stream_purchase_detail(
      c.purchase_filter, [&](const xiaotu::PurchaseDetailRow& row) {
        streamed.push_back(row);
        return true;
      });
  check(completed && streamed.size() == rows.size(), "流式采购明细行数应与一次性取数一致");
  xiaotu::ReportFilter page = c.purchase_filter;
  page.limit = 1;
  page.offset = 1;
  check(c.reports.purchase.purchase_detail(page).size() == 1, "采购明细分页应只返回 1 行");
  check(c.reports.purchase.purchase_detail_totals(page).rows == 2,
        "采购合计按全量计算，不受分页 offset 影响");
}

static std::vector<std::int64_t> ledger_ids(
    const std::vector<xiaotu::LedgerDetailRow>& rows) {
  std::vector<std::int64_t> ids;
  ids.reserve(rows.size());
  for (const auto& row : rows) ids.push_back(row.id);
  return ids;
}

static void seed_bulk_ledger(ReportContext& c) {
  constexpr int kBulkRows = 600;
  c.db.write([&](xiaotu::Conn& conn) {
    xiaotu::exec_sql(conn,
                     "INSERT INTO doc_header (doc_no, doc_type, doc_date, warehouse_id,"
                     " status, total_qty, total_amount_cents, created_at)"
                     " VALUES ('BULK-KEYSET', 'OTH_IN', '" + c.today + "', 1, 'APPROVED', 0, 0, '" +
                     xiaotu::now_text() + "');");
    const auto doc_id = conn.last_insert_id();
    for (int i = 0; i < kBulkRows; ++i) {
      xiaotu::Stmt stmt(conn,
                        "INSERT INTO stock_ledger (doc_id, doc_line_id, biz_type, biz_time,"
                        " warehouse_id, item_id, qty, amount_cents, created_at)"
                        " VALUES (?, ?, 'OTH_IN', ?, 1, ?, ?, 100, ?);");
      stmt.bind(1, doc_id).bind(2, static_cast<std::int64_t>(100000 + i))
          .bind(3, c.today + " 08:00:00").bind(4, c.item.id)
          .bind(5, xiaotu::qty_from_int(1)).bind(6, xiaotu::now_text());
      stmt.run();
    }
  });
}

static void check_bulk_keyset(ReportContext& c) {
  seed_bulk_ledger(c);
  xiaotu::ReportFilter bulk = c.filter;
  bulk.limit = 0;
  const auto all = c.reports.stock.stock_ledger(bulk);
  const auto totals = c.reports.stock.stock_ledger_totals(bulk);
  check(all.size() == static_cast<std::size_t>(totals.rows) && all.size() > 512,
        "跨批流式取数应覆盖全部流水（实际 " + std::to_string(all.size()) + "）");
  std::vector<xiaotu::LedgerDetailRow> streamed;
  const bool completed = c.reports.stock.stream_stock_ledger(
      bulk, [&](const xiaotu::LedgerDetailRow& row) {
        streamed.push_back(row);
        return true;
      });
  check(completed && ledger_ids(streamed) == ledger_ids(all),
        "跨批流式库存流水应与一次性取数逐行一致");
  auto page = bulk;
  page.limit = 520;
  page.offset = 5;
  const auto rows = c.reports.stock.stock_ledger(page);
  std::vector<xiaotu::LedgerDetailRow> page_streamed;
  const bool page_completed = c.reports.stock.stream_stock_ledger(
      page, [&](const xiaotu::LedgerDetailRow& row) {
        page_streamed.push_back(row);
        return true;
      });
  check(page_completed && rows.size() == 520 && ledger_ids(page_streamed) == ledger_ids(rows),
        "跨批分页（limit 520 / offset 5）应与一次性取数逐行一致");
}

static void check_streamed_xlsx() {
  xiaotu::XlsxStreamWriter writer("流式导出");
  check(writer.ok(), "流式 xlsx 写入器应能创建临时文件");
  writer.add_header_row({"序号", "金额（元）"});
  for (int i = 0; i < 3000; ++i) {
    writer.add_row({xiaotu::XlsxCell::text("行" + std::to_string(i)),
                    xiaotu::XlsxCell::money(12345)});
  }
  const std::string path = writer.finish();
  check(!path.empty(), "流式 xlsx 应组装出文件");
  if (path.empty()) return;
  std::ifstream stream(path, std::ios::binary);
  const std::string bytes{std::istreambuf_iterator<char>(stream),
                          std::istreambuf_iterator<char>()};
  const auto table = xiaotu::read_first_sheet(bytes);
  check(table.header == std::vector<std::string>{"序号", "金额（元）"}, "流式 xlsx 表头应完整");
  check(table.rows.size() == 3000, "流式 xlsx 应保留全部 3000 行");
  if (table.rows.size() == 3000) {
    const auto& last = table.rows.back();
    check(last.cells.size() == 2 && last.cells[0] == "行2999" && last.cells[1] == "123.45",
          "流式 xlsx 末行内容应正确");
  }
  std::error_code ignored;
  std::filesystem::remove(path, ignored);
}

int main() {
  const auto dir = std::filesystem::temp_directory_path() /
                   ("xiaotu-report-" + std::to_string(std::rand()));
  std::filesystem::create_directories(dir);
  {
    ReportContext c(dir);
    seed_sales(c);
    check_sales_summaries(c);
    check_sales_details(c);
    check_dashboard_and_ledger(c);
    check_purchase_reports(c);
    check_bulk_keyset(c);
    check_streamed_xlsx();
    xiaotu::test::check_partner_backfill(c.db, c.reports, c.today, c.purchase_filter, failures);
  }
  std::error_code ignored;
  std::filesystem::remove_all(dir, ignored);
  if (failures == 0) std::printf("report_smoke passed\n");
  return failures == 0 ? 0 : 1;
}
