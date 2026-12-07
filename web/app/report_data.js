/* app/report_data.js：通用报表筛选选项、分页请求与结果渲染。 */
import { escapeHtml, itemOptionText } from "./core_format.js";
import { api } from "./core_api.js";
import {
  reportBalanceQuery,
  reportLedgerQuery,
  reportOtherFlowQuery,
  reportPeriodQuery,
  reportPurchaseQuery,
} from "./report_context.js";
import {
  balancesTableHtml,
  goodsFlowTableHtml,
  inventorySummaryTableHtml,
  ledgerTableHtml,
  otherFlowTableHtml,
  profitTableHtml,
} from "./report_tables_stock.js";
import {
  agingTableHtml,
  fundBalancesTableHtml,
  fundLedgerTableHtml,
  purchaseDetailTableHtml,
  purchaseSummaryTableHtml,
} from "./report_tables_trade.js";

function fillReportSelect(select, rows, allLabel, label) {
  const previous = select.value;
  select.innerHTML =
    `<option value="0">${allLabel}</option>` +
    rows
      .filter((row) => row.status)
      .map((row) => `<option value="${row.id}">${escapeHtml(label(row))}</option>`)
      .join("");
  if (previous && [...select.options].some((option) => option.value === previous)) {
    select.value = previous;
  }
}

function fillFundAccounts(ctx, accounts) {
  const previous = ctx.fundAccountSelect.value;
  ctx.fundAccountSelect.innerHTML =
    '<option value="all">全部账户</option>' +
    accounts
      .map(
        (row) =>
          `<option value="${row.id}">${escapeHtml(row.code)} ${escapeHtml(row.name)}${
            row.status ? "" : "（停用）"
          }</option>`
      )
      .join("") + '<option value="0">未指定账户</option>';
  // 页面默认「全部账户」，其余情况保留上一次选择。
  ctx.fundAccountSelect.value =
    previous &&
    (previous === "all" || previous === "0" || accounts.some((row) => String(row.id) === previous))
      ? previous
      : "all";
}

export async function loadReportFilterOptions(ctx) {
  const [accounts, suppliers, items, warehouses] = await Promise.all([
    api("GET", "/api/fund-accounts"),
    api("GET", "/api/suppliers"),
    api("GET", "/api/items"),
    api("GET", "/api/warehouses"),
  ]);
  fillFundAccounts(ctx, accounts);
  fillReportSelect(ctx.purchaseSupplierSelect, suppliers, "全部供应商", (row) => row.code + " " + row.name);
  fillReportSelect(ctx.purchaseItemSelect, items, "全部商品", itemOptionText);
  fillReportSelect(ctx.purchaseWarehouseSelect, warehouses, "全部仓库", (row) => row.code + " " + row.name);
  fillReportSelect(ctx.balanceWarehouseSelect, warehouses, "全部仓库", (row) => row.code + " " + row.name);
  fillReportSelect(ctx.balanceItemSelect, items, "全部商品", itemOptionText);
  fillReportSelect(ctx.otherFlowWarehouseSelect, warehouses, "全部仓库", (row) => row.code + " " + row.name);
}

function reportPagerHtml(page, pages, total) {
  return `<button class="btn" type="button" data-page="${page - 1}" ${
    page <= 1 ? "disabled" : ""
  }>上一页</button>
    <span>第 ${page} / ${pages} 页（共 ${total} 行）</span>
    <button class="btn" type="button" data-page="${page + 1}" ${
      page >= pages ? "disabled" : ""
    }>下一页</button>`;
}

export function renderReportPager(ctx, element, data, page, onPage) {
  const total = Number(data.total || 0);
  const count = (data.rows || []).length;
  if (total <= ctx.pageSize) {
    element.innerHTML = "";
    return;
  }
  const pages = Math.max(1, Math.ceil(total / ctx.pageSize));
  element.innerHTML = reportPagerHtml(page, pages, total);
  element.onclick = (event) => {
    const button = event.target.closest("button[data-page]");
    if (!button || button.disabled) return;
    const next = Number(button.dataset.page);
    if (next === page || next < 1) return;
    onPage(next);
  };
  if (count === 0 && page > 1) {
    // 筛选后页码越界，回到最后一页。
    onPage(pages);
  }
}

function reportRangeHint(result, rows) {
  return result.total > rows.length
    ? `共 ${result.total} 行，当前显示第 ${result.offset + 1}–${
        result.offset + rows.length
      } 行；可翻页或导出 CSV / Excel 查看全部`
    : `共 ${result.total || 0} 行`;
}

function renderLedgerReport(ctx, ledger) {
  const rows = ledger.rows || [];
  ctx.ledgerHint.textContent = reportRangeHint(ledger, rows);
  renderReportPager(ctx, ctx.ledgerPager, ledger, ctx.ledgerPage, (page) => {
    ctx.ledgerPage = page;
    ctx.reload();
  });
  ctx.ledgerTable.innerHTML = ledgerTableHtml(ledger);
}

function renderPurchaseReport(ctx, detail, summary) {
  const rows = detail.rows || [];
  ctx.purchaseDetailHint.textContent = reportRangeHint(detail, rows);
  renderReportPager(ctx, ctx.purchasePager, detail, ctx.purchasePage, (page) => {
    ctx.purchasePage = page;
    ctx.reload();
  });
  ctx.purchaseDetailTable.innerHTML = purchaseDetailTableHtml(detail);
  ctx.purchaseSummaryTable.innerHTML = purchaseSummaryTableHtml(
    summary,
    ctx.purchaseBySelect.value === "item"
  );
}

function reportRequests(ctx) {
  const period = reportPeriodQuery(ctx);
  const purchaseQ = reportPurchaseQuery(ctx);
  const fundQuery =
    period + "&account_id=" + encodeURIComponent(ctx.fundAccountSelect.value || "0");
  return [
    api("GET", "/api/reports/stock-balance" + reportBalanceQuery(ctx)),
    api(
      "GET",
      "/api/reports/stock-ledger" +
        reportLedgerQuery(ctx) +
        "&limit=" + ctx.pageSize +
        "&offset=" + (ctx.ledgerPage - 1) * ctx.pageSize
    ),
    api("GET", "/api/reports/goods-flow" + period),
    api("GET", "/api/reports/inventory-summary" + period),
    ctx.profitAllowed
      ? api("GET", "/api/reports/sales-profit" + period)
      : Promise.resolve([]),
    api("GET", "/api/reports/ar-ap-aging?direction=" + ctx.directionSelect.value),
    api("GET", "/api/reports/fund-ledger" + fundQuery),
    api("GET", "/api/reports/fund-balances?as_of=" + encodeURIComponent(ctx.toInput.value)),
    api(
      "GET",
      "/api/reports/purchase-detail" +
        purchaseQ +
        "&limit=" + ctx.pageSize +
        "&offset=" + (ctx.purchasePage - 1) * ctx.pageSize
    ),
    api(
      "GET",
      "/api/reports/purchase-summary" + purchaseQ + "&by=" + ctx.purchaseBySelect.value
    ),
    api("GET", "/api/reports/other-flow-summary" + reportOtherFlowQuery(ctx)),
  ];
}

function renderReportResults(ctx, results) {
  const [
    balances, ledger, flows, summary, profit, aging,
    fundLedger, fundBalances, purchaseDetail, purchaseSummary, otherFlow,
  ] = results;
  ctx.fundLedgerTable.innerHTML = fundLedgerTableHtml(fundLedger);
  ctx.fundBalancesTable.innerHTML = fundBalancesTableHtml(fundBalances);
  ctx.balancesTable.innerHTML = balancesTableHtml(balances);
  renderLedgerReport(ctx, ledger);
  ctx.flowsTable.innerHTML = goodsFlowTableHtml(flows);
  ctx.summaryTable.innerHTML = inventorySummaryTableHtml(summary);
  // 社区版不渲染毛利卡片，profitTable 为空时整段跳过。
  if (ctx.profitTable) ctx.profitTable.innerHTML = profitTableHtml(profit);
  ctx.agingTable.innerHTML = agingTableHtml(aging);
  renderPurchaseReport(ctx, purchaseDetail, purchaseSummary);
  ctx.otherFlowTable.innerHTML = otherFlowTableHtml(otherFlow);
}

export async function reloadReport(ctx) {
  await loadReportFilterOptions(ctx);
  const results = await Promise.all(reportRequests(ctx));
  renderReportResults(ctx, results);
}
