/* app/report_context.js：通用报表页的 DOM 引用、分页状态与查询函数。 */

export function createReportContext(mount, profitAllowed) {
  const role = (name) => mount.querySelector(`[data-role="${name}"]`);
  const ctx = {
    mount,
    profitAllowed,
    fromInput: role("from"),
    toInput: role("to"),
    directionSelect: role("direction"),
    balancesTable: role("balances"),
    balanceWarehouseSelect: role("balance-warehouse"),
    balanceItemSelect: role("balance-item"),
    balanceHideZero: role("balance-hide-zero"),
    ledgerTable: role("ledger"),
    ledgerFlowSelect: role("ledger-flow"),
    ledgerCategorySelect: role("ledger-category"),
    ledgerHint: role("ledger-hint"),
    ledgerPager: role("ledger-pager"),
    purchasePager: role("purchase-pager"),
    flowsTable: role("flows"),
    summaryTable: role("summary"),
    profitTable: role("profit"),
    agingTable: role("aging"),
    fundAccountSelect: role("fund-account"),
    fundLedgerTable: role("fund-ledger"),
    fundBalancesTable: role("fund-balances"),
    purchaseBySelect: role("purchase-by"),
    purchaseSupplierSelect: role("purchase-supplier"),
    purchaseItemSelect: role("purchase-item"),
    purchaseWarehouseSelect: role("purchase-warehouse"),
    purchaseDetailTable: role("purchase-detail"),
    purchaseDetailHint: role("purchase-detail-hint"),
    purchaseSummaryTable: role("purchase-summary"),
    otherFlowCategorySelect: role("other-flow-category"),
    otherFlowWarehouseSelect: role("other-flow-warehouse"),
    otherFlowTable: role("other-flow"),
    pageSize: 200,
    ledgerPage: 1,
    purchasePage: 1,
    reload: async () => {},
  };
  ctx.queries = reportQueries(ctx);
  return ctx;
}

export function reportPeriodQuery(ctx) {
  return (
    "?from=" + encodeURIComponent(ctx.fromInput.value) +
    "&to=" + encodeURIComponent(ctx.toInput.value)
  );
}

export function reportLedgerQuery(ctx) {
  let query = ctx.ledgerFlowSelect.value
    ? reportPeriodQuery(ctx) + "&flow=" + ctx.ledgerFlowSelect.value
    : reportPeriodQuery(ctx);
  if (ctx.ledgerCategorySelect.value) {
    query += "&biz_category=" + encodeURIComponent(ctx.ledgerCategorySelect.value);
  }
  return query;
}

export function reportBalanceQuery(ctx) {
  return (
    "?warehouse_id=" + encodeURIComponent(ctx.balanceWarehouseSelect.value || "0") +
    "&item_id=" + encodeURIComponent(ctx.balanceItemSelect.value || "0") +
    "&hide_zero=" + (ctx.balanceHideZero.checked ? "1" : "0")
  );
}

export function reportPurchaseQuery(ctx) {
  return (
    reportPeriodQuery(ctx) +
    "&supplier_id=" + encodeURIComponent(ctx.purchaseSupplierSelect.value || "0") +
    "&item_id=" + encodeURIComponent(ctx.purchaseItemSelect.value || "0") +
    "&warehouse_id=" + encodeURIComponent(ctx.purchaseWarehouseSelect.value || "0")
  );
}

export function reportOtherFlowQuery(ctx) {
  let query = reportPeriodQuery(ctx);
  if (ctx.otherFlowWarehouseSelect.value) {
    query += "&warehouse_id=" + encodeURIComponent(ctx.otherFlowWarehouseSelect.value);
  }
  if (ctx.otherFlowCategorySelect.value) {
    query += "&biz_category=" + encodeURIComponent(ctx.otherFlowCategorySelect.value);
  }
  return query;
}

export function reportQueries(ctx) {
  return {
    period: () => reportPeriodQuery(ctx),
    balance: () => reportBalanceQuery(ctx),
    ledger: () => reportLedgerQuery(ctx),
    purchase: () => reportPurchaseQuery(ctx),
    otherFlow: () => reportOtherFlowQuery(ctx),
    purchaseBy: () => ctx.purchaseBySelect.value,
    direction: () => ctx.directionSelect.value,
    fundAccount: () => ctx.fundAccountSelect.value,
    to: () => ctx.toInput.value,
  };
}
