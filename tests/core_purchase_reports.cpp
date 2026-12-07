#include "core_stage.h"

namespace xiaotu::test_core {

void stage_purchase_reports_part_4(MainFixture& f, SharedState& state, auto& purchase_filter, auto& make_edge);
void stage_purchase_reports_part_5(MainFixture& f, SharedState& state, auto& report_supplier, auto& purchase_filter);

auto stage_purchase_reports_part_1(MainFixture& f, SharedState& state) {
      auto& db = f.db;
      auto& items = f.items;
      auto& warehouses = f.warehouses;
      auto& suppliers = f.suppliers;
      auto& customers = f.customers;
      auto& units = f.units;
      auto& documents = f.documents;
      auto& stock = f.stock;
      auto& finance = f.finance;
      auto& settlements = f.settlements;
      auto& reports = f.reports;
      auto& warehouse_list = f.warehouse_list;
      auto& report_item = state.report_item;
      auto& only_return = state.only_return;
      auto& higher_return = state.higher_return;
      auto& equal_qty = state.equal_qty;
      auto& supplier = state.supplier;
      auto& edge_supplier = state.edge_supplier;
      auto& edge_stock_supplier = state.edge_stock_supplier;
      // 采购报表：入库为正、退货为负；汇总按净额计算均价（整数四舍五入）。
      const auto report_supplier = suppliers.create(
          xiaotu::gen::SupplierRow{.code = "GYS900", .name = "报表供应商"});
      report_item =
          items.create(xiaotu::gen::ItemRow{.code = "PR01", .name = "采购报表商品"});
      const auto make_purchase = [&](const std::string& doc_type, std::int64_t qty,
                                     std::int64_t price_cents) {
        xiaotu::DocInput doc;
        doc.doc_type = doc_type;
        doc.warehouse_id = warehouse_list.at(0).id;
        doc.doc_date = kToday;
        doc.partner_id = report_supplier.id;
        doc.lines.push_back(xiaotu::DocLineInput{.item_id = report_item.id, .qty = qty,
                                                 .price_cents = price_cents});
        return documents.save_and_approve(doc);
      };
      make_purchase("PUR_IN", q(10), 1000);
      make_purchase("PUR_IN", q(5), 1200);
      make_purchase("PUR_RET", q(4), 1000);

      xiaotu::ReportFilter purchase_filter;
      purchase_filter.from = kMonthStart;
      purchase_filter.to = kToday;
      purchase_filter.item_id = report_item.id;
  return std::tuple{report_supplier, purchase_filter};
}

static bool purchase_detail_sorted(const std::vector<xiaotu::PurchaseDetailRow>& rows) {
  for (std::size_t i = 1; i < rows.size(); ++i) {
    if (rows[i - 1].date > rows[i].date ||
        (rows[i - 1].date == rows[i].date && rows[i - 1].doc_no > rows[i].doc_no)) {
      return false;
    }
  }
  return true;
}

auto stage_purchase_reports_part_2(MainFixture& f, SharedState& state, auto& report_supplier, auto& purchase_filter) {
      auto& db = f.db;
      auto& items = f.items;
      auto& warehouses = f.warehouses;
      auto& suppliers = f.suppliers;
      auto& customers = f.customers;
      auto& units = f.units;
      auto& documents = f.documents;
      auto& stock = f.stock;
      auto& finance = f.finance;
      auto& settlements = f.settlements;
      auto& reports = f.reports;
      auto& warehouse_list = f.warehouse_list;
      auto& report_item = state.report_item;
      auto& only_return = state.only_return;
      auto& higher_return = state.higher_return;
      auto& equal_qty = state.equal_qty;
      auto& supplier = state.supplier;
      auto& edge_supplier = state.edge_supplier;
      auto& edge_stock_supplier = state.edge_stock_supplier;
      const auto purchase_rows = reports.purchase.purchase_detail(purchase_filter);
      check(purchase_rows.size() == 3, "采购明细应含两笔入库与一笔退货");
      const bool detail_sorted = purchase_detail_sorted(purchase_rows);
      check(detail_sorted, "采购明细应按日期、单号升序");
      check(purchase_rows.front().kind == "采购入库" && purchase_rows.front().qty == q(10) &&
                purchase_rows.front().amount_cents == 10000,
            "采购明细入库行数量与金额应为正");
      check(purchase_rows.back().kind == "采购退货" && purchase_rows.back().qty == -q(4) &&
                purchase_rows.back().amount_cents == -4000 &&
                purchase_rows.back().price_cents == 1000,
            "采购明细退货行数量与金额应为负、单价保持正数");
      const auto purchase_totals = reports.purchase.purchase_detail_totals(purchase_filter);
      check(purchase_totals.rows == 3 && purchase_totals.qty == q(11) &&
                purchase_totals.amount_cents == 12000,
            "采购明细合计应按全量计算且不依赖行数上限");

      purchase_filter.item_id = 0;
      purchase_filter.supplier_id = report_supplier.id;
      const auto by_supplier = reports.purchase.purchase_summary_by_supplier(purchase_filter);
      check(by_supplier.size() == 1 && by_supplier.front().supplier == "报表供应商",
            "按供应商汇总应返回一行并取档案名称");
      check(by_supplier.front().qty == q(11) && by_supplier.front().amount_cents == 12000,
            "按供应商汇总应为净数量 11、净金额 12000 分");
      check(by_supplier.front().in_qty == q(15) && by_supplier.front().in_amount_cents == 16000 &&
                by_supplier.front().return_amount_cents == 4000 && by_supplier.front().has_inbound,
            "按供应商汇总应分列入库数量 15、入库金额 16000、退货额 4000");
      check(by_supplier.front().avg_price_cents == 1067,
            "入库均价只取入库行（16000 ÷ 15 = 10.67 元），退货不参与");
      const auto supplier_totals = reports.purchase.purchase_summary_totals(purchase_filter);
  return supplier_totals;
}

auto stage_purchase_reports_part_3(MainFixture& f, SharedState& state, auto& purchase_filter, auto& supplier_totals) {
      auto& db = f.db;
      auto& items = f.items;
      auto& warehouses = f.warehouses;
      auto& suppliers = f.suppliers;
      auto& customers = f.customers;
      auto& units = f.units;
      auto& documents = f.documents;
      auto& stock = f.stock;
      auto& finance = f.finance;
      auto& settlements = f.settlements;
      auto& reports = f.reports;
      auto& warehouse_list = f.warehouse_list;
      auto& report_item = state.report_item;
      auto& only_return = state.only_return;
      auto& higher_return = state.higher_return;
      auto& equal_qty = state.equal_qty;
      auto& supplier = state.supplier;
      auto& edge_supplier = state.edge_supplier;
      auto& edge_stock_supplier = state.edge_stock_supplier;
      check(supplier_totals.qty == q(11) && supplier_totals.amount_cents == 12000 &&
                supplier_totals.in_qty == q(15) &&
                supplier_totals.in_amount_cents == 16000 &&
                supplier_totals.return_amount_cents == 4000 &&
                supplier_totals.avg_price_cents == 1067,
            "采购汇总合计应按全量入库行计算均价，不能对分组均价再平均");

      purchase_filter.item_id = report_item.id;
      const auto by_item = reports.purchase.purchase_summary_by_item(purchase_filter);
      check(by_item.size() == 1 && by_item.front().item_code == "PR01" &&
                by_item.front().qty == q(11) && by_item.front().amount_cents == 12000 &&
                by_item.front().avg_price_cents == 1067,
            "按商品汇总应与按供应商汇总的入库均价一致");

      // 三种边界：只有退货、退货价高于进货价、入库与退货数量相等。
      edge_supplier = suppliers.create(
          xiaotu::gen::SupplierRow{.code = "GYS901", .name = "边界供应商"});
      // 只退货组的库存由另一家供应商入库提供，保证筛选 edge_supplier 时只有退货行。
      edge_stock_supplier = suppliers.create(
          xiaotu::gen::SupplierRow{.code = "GYS902", .name = "边界备货供应商"});
      const auto make_edge = [&](const std::string& doc_type, std::int64_t item_id,
                                 std::int64_t qty, std::int64_t price_cents,
                                 std::int64_t supplier_id) {
        xiaotu::DocInput doc;
        doc.doc_type = doc_type;
        doc.warehouse_id = warehouse_list.at(0).id;
        doc.doc_date = kToday;
        doc.partner_id = supplier_id;
        doc.lines.push_back(
            xiaotu::DocLineInput{.item_id = item_id, .qty = qty, .price_cents = price_cents});
        return documents.save_and_approve(doc);
      };
      only_return = items.create(xiaotu::gen::ItemRow{.code = "PR02", .name = "只退货商品"});
      make_edge("PUR_IN", only_return.id, q(10), 1000, edge_stock_supplier.id);
      make_edge("PUR_RET", only_return.id, q(3), 2000, edge_supplier.id);
      higher_return = items.create(
          xiaotu::gen::ItemRow{.code = "PR03", .name = "退价高于进价商品"});
      make_edge("PUR_IN", higher_return.id, q(10), 1000, edge_supplier.id);
      make_edge("PUR_RET", higher_return.id, q(2), 1500, edge_supplier.id);
      equal_qty =
          items.create(xiaotu::gen::ItemRow{.code = "PR04", .name = "入库退货相等商品"});
      make_edge("PUR_IN", equal_qty.id, q(5), 800, edge_supplier.id);
  return make_edge;
}

void stage_purchase_reports_part_4(MainFixture& f, SharedState& state, auto& purchase_filter, auto& make_edge) {
      auto& db = f.db;
      auto& items = f.items;
      auto& warehouses = f.warehouses;
      auto& suppliers = f.suppliers;
      auto& customers = f.customers;
      auto& units = f.units;
      auto& documents = f.documents;
      auto& stock = f.stock;
      auto& finance = f.finance;
      auto& settlements = f.settlements;
      auto& reports = f.reports;
      auto& warehouse_list = f.warehouse_list;
      auto& report_item = state.report_item;
      auto& only_return = state.only_return;
      auto& higher_return = state.higher_return;
      auto& equal_qty = state.equal_qty;
      auto& supplier = state.supplier;
      auto& edge_supplier = state.edge_supplier;
      auto& edge_stock_supplier = state.edge_stock_supplier;
      make_edge("PUR_RET", equal_qty.id, q(5), 800, edge_supplier.id);

      xiaotu::ReportFilter edge_filter;
      edge_filter.from = kMonthStart;
      edge_filter.to = kToday;
      edge_filter.supplier_id = edge_supplier.id;
      const auto edge_rows = reports.purchase.purchase_summary_by_item(edge_filter);
      const auto find_edge = [&](const std::string& code) {
        for (const auto& row : edge_rows) {
          if (row.item_code == code) return row;
        }
        return xiaotu::PurchaseItemSummaryRow{};
      };
      const auto only_return_row = find_edge("PR02");
      check(!only_return_row.has_inbound && only_return_row.in_qty == 0 &&
                only_return_row.qty == -q(3) && only_return_row.return_amount_cents == 6000,
            "只有退货的分组应无入库、净数量为负、退货额单列");
      const auto higher_return_row = find_edge("PR03");
      check(higher_return_row.has_inbound && higher_return_row.avg_price_cents == 1000 &&
                higher_return_row.return_amount_cents == 3000 &&
                higher_return_row.amount_cents == 7000,
            "退价高于进价时均价仍取入库价，退货额按实际退货金额单列");
      const auto equal_row = find_edge("PR04");
      check(equal_row.has_inbound && equal_row.qty == 0 && equal_row.amount_cents == 0 &&
                equal_row.avg_price_cents == 800,
            "入库与退货数量相等时净数量为 0，均价仍为入库均价");
      edge_filter.supplier_id = 0;
      edge_filter.item_id = only_return.id;
      edge_filter.supplier_id = edge_supplier.id;
      const auto only_return_totals = reports.purchase.purchase_summary_totals(edge_filter);
      check(only_return_totals.qty == -q(3) && only_return_totals.in_qty == 0 &&
                !only_return_totals.has_inbound,
            "合计口径下无入库行时应标记无入库，由前端显示「—」");

      purchase_filter.supplier_id = 999999;
      check(reports.purchase.purchase_summary_by_supplier(purchase_filter).empty() &&
                reports.purchase.purchase_detail(purchase_filter).empty(),
            "按不存在的供应商筛选应返回空");
}

void stage_purchase_reports_part_5(MainFixture& f, SharedState& state, auto& report_supplier, auto& purchase_filter) {
      auto& db = f.db;
      auto& items = f.items;
      auto& warehouses = f.warehouses;
      auto& suppliers = f.suppliers;
      auto& customers = f.customers;
      auto& units = f.units;
      auto& documents = f.documents;
      auto& stock = f.stock;
      auto& finance = f.finance;
      auto& settlements = f.settlements;
      auto& reports = f.reports;
      auto& warehouse_list = f.warehouse_list;
      auto& report_item = state.report_item;
      auto& only_return = state.only_return;
      auto& higher_return = state.higher_return;
      auto& equal_qty = state.equal_qty;
      auto& supplier = state.supplier;
      auto& edge_supplier = state.edge_supplier;
      auto& edge_stock_supplier = state.edge_stock_supplier;
      purchase_filter.supplier_id = report_supplier.id;
      purchase_filter.warehouse_id = 999999;
      check(reports.purchase.purchase_detail(purchase_filter).empty(), "按不存在的仓库筛选应返回空");
}

void stage_purchase_reports(MainFixture& f, SharedState& state) {
  auto [report_supplier, purchase_filter] = stage_purchase_reports_part_1(f, state);
  auto supplier_totals = stage_purchase_reports_part_2(f, state, report_supplier, purchase_filter);
  auto make_edge = stage_purchase_reports_part_3(f, state, purchase_filter, supplier_totals);
  stage_purchase_reports_part_4(f, state, purchase_filter, make_edge);
  stage_purchase_reports_part_5(f, state, report_supplier, purchase_filter);
}

}  // namespace xiaotu::test_core
