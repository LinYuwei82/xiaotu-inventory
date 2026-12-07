/* app/report_events.js：通用报表页刷新、筛选与分页重置事件。 */
import { wireReportDownloads, wireReportPrints } from "./report_actions.js";

export function bindReportEvents(ctx) {
  wireReportDownloads(ctx.mount, ctx.queries, ctx.profitAllowed);
  wireReportPrints(ctx.mount, ctx.queries, ctx.profitAllowed);

  const reload = () => ctx.reload();
  const resetLedgerPage = () => {
    ctx.ledgerPage = 1;
    return reload();
  };
  const resetPurchasePage = () => {
    ctx.purchasePage = 1;
    return reload();
  };

  ctx.mount.querySelector('[data-role="refresh"]').addEventListener("click", reload);
  ctx.directionSelect.addEventListener("change", reload);
  ctx.fundAccountSelect.addEventListener("change", reload);
  ctx.balanceWarehouseSelect.addEventListener("change", reload);
  ctx.balanceItemSelect.addEventListener("change", reload);
  ctx.balanceHideZero.addEventListener("change", reload);
  ctx.ledgerFlowSelect.addEventListener("change", resetLedgerPage);
  ctx.ledgerCategorySelect.addEventListener("change", resetLedgerPage);
  ctx.purchaseBySelect.addEventListener("change", resetPurchasePage);
  ctx.purchaseSupplierSelect.addEventListener("change", resetPurchasePage);
  ctx.purchaseItemSelect.addEventListener("change", resetPurchasePage);
  ctx.purchaseWarehouseSelect.addEventListener("change", resetPurchasePage);
  ctx.otherFlowCategorySelect.addEventListener("change", reload);
  ctx.otherFlowWarehouseSelect.addEventListener("change", reload);
}
