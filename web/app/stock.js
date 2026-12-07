// @ts-check
/* app/stock.js：库存查询页与角色常量。
 * 由原 web/app.js 按职责拆出，供本模块与入口共同加载。
 */
import { api } from "./core_api.js";
import {
  filterStockLedger,
  stockBalancesHtml,
  stockLedgerHtml,
  stockPageHtml,
} from "./stock_view.js";
import { runCostRecalc } from "./stock_recalc.js";

function stockElements(mount) {
  return {
    balancesTable: mount.querySelector('[data-role="balances"]'),
    ledgerTable: mount.querySelector('[data-role="ledger"]'),
    ledgerFlowSelect: mount.querySelector('[data-role="flow"]'),
    recalcTable: mount.querySelector('[data-role="recalc"]'),
    recalcSummary: mount.querySelector('[data-role="recalc-summary"]'),
  };
}

async function reloadStock(ctx) {
  const [balances, ledger] = await Promise.all([
    api("GET", "/api/stock/balances"),
    api("GET", "/api/stock/ledger" + (ctx.itemFilter ? "?item_id=" + ctx.itemFilter : "")),
  ]);
  ctx.balancesTable.innerHTML = stockBalancesHtml(balances);
  const visible = filterStockLedger(ledger, ctx.ledgerFlowSelect.value);
  ctx.ledgerTable.innerHTML = stockLedgerHtml(visible);
}

export async function stockPage(mount) {
  const ctx = { mount, itemFilter: 0 };
  mount.innerHTML = stockPageHtml();
  Object.assign(ctx, stockElements(mount));
  ctx.reload = () => reloadStock(ctx);
  mount.querySelector('[data-role="refresh"]').addEventListener("click", () => ctx.reload());
  ctx.ledgerFlowSelect.addEventListener("change", () => ctx.reload());
  mount.querySelector('[data-role="recalc"]').addEventListener("click", () => runCostRecalc(ctx));
  await ctx.reload();
}

// ---------- 用户管理 ----------
export const USER_ROLES = [
  { value: "admin", label: "管理员" },
  { value: "operator", label: "操作员" },
  { value: "viewer", label: "只读" },
];
