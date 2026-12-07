// @ts-check
/* app/finance.js：收付款等财务页。
 * 由原 web/app.js 按职责拆出，供本模块与入口共同加载。
 */
import { showNotice } from "./core_state.js";
import { escapeHtml } from "./core_format.js";
import { askAlert, askConfirm, askPrompt } from "./core_dialog.js";
import { api } from "./core_api.js";
import {
  allocationRowsHtml,
  financePageHtml,
  outstandingRowsHtml,
  settlementRowsHtml,
} from "./finance_view.js";

const METHOD_TEXT = { CASH: "现金", BANK: "银行", WECHAT: "微信", ALIPAY: "支付宝", OTHER: "其他" };
const methodText = (value) => METHOD_TEXT[value] || (value ? value : "未记录");

function financeElements(mount) {
  return {
    directionSelect: mount.querySelector('[data-role="direction"]'),
    partnerSelect: mount.querySelector('[data-role="partner"]'),
    accountSelect: mount.querySelector('[data-role="account"]'),
    methodSelect: mount.querySelector('[data-role="method"]'),
    amountInput: mount.querySelector('[data-role="amount"]'),
    dateInput: mount.querySelector('[data-role="date"]'),
    operatorInput: mount.querySelector('[data-role="operator"]'),
    noteInput: mount.querySelector('[data-role="note"]'),
    rowsTable: mount.querySelector('[data-role="rows"]'),
    settlementsTable: mount.querySelector('[data-role="settlements"]'),
    allocationsTable: mount.querySelector('[data-role="allocations"]'),
  };
}

function renderAllocations(ctx) {
  ctx.allocationsTable.innerHTML = allocationRowsHtml(ctx.allocations);
  ctx.allocationsTable.querySelectorAll("[data-alloc]").forEach((box) => {
    box.addEventListener("change", () => {
      ctx.allocations[Number(box.dataset.alloc)].selected = box.checked;
      renderAllocations(ctx);
    });
  });
  ctx.allocationsTable.querySelectorAll("[data-alloc-amount]").forEach((input) => {
    input.addEventListener("input", () => {
      ctx.allocations[Number(input.dataset.allocAmount)].amount = input.value;
    });
  });
}

async function loadPartnerOptions(ctx) {
  const isReceipt = ctx.directionSelect.value === "1";
  const list = await api("GET", isReceipt ? "/api/customers" : "/api/suppliers");
  ctx.partners = list;
  const previous = ctx.partnerSelect.value;
  const prefix = isReceipt ? "C:" : "S:";
  ctx.partnerSelect.innerHTML =
    '<option value="">请选择</option>' +
    list.filter((row) => row.status)
      .map((row) => `<option value="${prefix}${row.id}">${escapeHtml(row.code)} ${escapeHtml(row.name)}</option>`)
      .join("");
  if (previous && list.some((row) => prefix + row.id === previous)) ctx.partnerSelect.value = previous;
}

async function loadAccounts(ctx) {
  ctx.accounts = await api("GET", "/api/fund-accounts");
  const active = ctx.accounts.filter((row) => row.status);
  const previous = ctx.accountSelect.value;
  ctx.accountSelect.innerHTML = active.length
    ? active.map((row) => `<option value="${row.id}">${escapeHtml(row.code)} ${escapeHtml(row.name)}</option>`).join("")
    : '<option value="">请先在「资金账户」建档</option>';
  if (previous && active.some((row) => String(row.id) === previous)) ctx.accountSelect.value = previous;
}

function allocationFromEntry(row) {
  return {
    ...row,
    selected: false,
    amount: (Math.abs(row.outstanding_cents) / 100).toFixed(2),
  };
}

async function loadEntries(ctx) {
  const partnerKey = ctx.partnerSelect.value;
  if (!partnerKey) {
    ctx.entries = [];
    ctx.allocations = [];
  } else {
    ctx.entries = await api(
      "GET",
      "/api/ar-ap?direction=" + ctx.directionSelect.value +
        "&partner_key=" + encodeURIComponent(partnerKey)
    );
    ctx.allocations = ctx.entries
      .filter((row) => row.outstanding_cents !== 0 && row.status !== "VOIDED")
      .map(allocationFromEntry);
  }
  ctx.rowsTable.innerHTML = outstandingRowsHtml(ctx.entries.filter((row) => row.status !== "VOIDED"));
  renderAllocations(ctx);
}

function accountName(ctx, id) {
  const found = ctx.accounts.find((row) => String(row.id) === String(id));
  return found ? found.name : "未指定账户";
}

async function reverseSettlement(ctx, row) {
  if (!(await askConfirm(`撤销收付款 ${row.settle_no}？`))) return;
  try {
    await api("POST", `/api/settlements/${row.id}/reverse`, {});
    await ctx.reload();
  } catch (error) {
    await askAlert(error.message);
  }
}

function bindSettlementReverse(ctx, rows) {
  rows.forEach((row, index) => {
    const button = ctx.settlementsTable.querySelector(`[data-reverse="${index}"]`);
    if (button) button.addEventListener("click", () => reverseSettlement(ctx, row));
  });
}

async function reloadFinance(ctx) {
  await Promise.all([loadPartnerOptions(ctx), loadAccounts(ctx)]);
  const settlements = await api("GET", "/api/settlements?direction=" + ctx.directionSelect.value);
  await loadEntries(ctx);
  ctx.settlementsTable.innerHTML = settlementRowsHtml(
    settlements,
    (id) => accountName(ctx, id),
    methodText
  );
  bindSettlementReverse(ctx, settlements);
}

async function settleEntry(ctx, entry) {
  const defaultAmount = (Math.abs(entry.outstanding_cents) / 100).toFixed(2);
  const input = await askPrompt("本次核销金额（元）", defaultAmount);
  if (input === null) return;
  const value = Number(input);
  if (!Number.isFinite(value) || value <= 0) {
    await askAlert("请输入大于 0 的金额");
    return;
  }
  const cents = Math.round(value * 100) * Math.sign(entry.outstanding_cents);
  try {
    await api("POST", "/api/settlements", {
      direction: Number(ctx.directionSelect.value),
      partner_key: entry.partner_key,
      amount_cents: Math.abs(cents),
      account_id: Number(ctx.accountSelect.value || 0),
      method: ctx.methodSelect.value,
      allocations: [{ entry_id: entry.id, amount_cents: cents }],
      note: "",
    });
    await ctx.reload();
  } catch (error) {
    await askAlert(error.message);
  }
}

async function collectAllocations(ctx, amountCents) {
  const payload = [];
  let allocated = 0;
  for (const row of ctx.allocations) {
    if (!row.selected) continue;
    const lineAmount = Number(row.amount);
    if (!Number.isFinite(lineAmount) || lineAmount <= 0) {
      await askAlert("分摊金额必须大于 0");
      return null;
    }
    const cents = Math.round(lineAmount * 100) * Math.sign(row.outstanding_cents);
    allocated += Math.abs(cents);
    payload.push({ entry_id: row.id, amount_cents: cents });
  }
  if (allocated > amountCents) {
    await askAlert("分摊合计不能超过收付款金额");
    return null;
  }
  return payload;
}

async function validateNewSettlement(ctx) {
  if (!ctx.partnerSelect.value) {
    await askAlert("请选择往来单位");
    return null;
  }
  if (!ctx.accountSelect.value) {
    await askAlert("请先在「资金账户」建档并启用");
    return null;
  }
  const amount = Number(ctx.amountInput.value);
  if (!Number.isFinite(amount) || amount <= 0) {
    await askAlert("请输入大于 0 的金额");
    return null;
  }
  const amountCents = Math.round(amount * 100);
  const allocations = await collectAllocations(ctx, amountCents);
  return allocations === null ? null : { amountCents, allocations };
}

async function createSettlement(ctx, amountCents, allocations) {
  const partnerKey = ctx.partnerSelect.value;
  const partner = ctx.partners.find((row) => String(row.id) === partnerKey.slice(2));
  try {
    await api("POST", "/api/settlements", {
      direction: Number(ctx.directionSelect.value),
      partner_key: partnerKey,
      partner_name: partner ? partner.name : "",
      amount_cents: amountCents,
      account_id: Number(ctx.accountSelect.value),
      method: ctx.methodSelect.value,
      operator: ctx.operatorInput.value.trim(),
      settled_on: ctx.dateInput.value,
      note: ctx.noteInput.value.trim(),
      allocations,
    });
    ctx.amountInput.value = "0.00";
    ctx.noteInput.value = "";
    await ctx.reload();
    showNotice("收付款单已保存", "ok");
  } catch (error) {
    await askAlert(error.message);
  }
}

async function submitSettlement(ctx) {
  const valid = await validateNewSettlement(ctx);
  if (valid) await createSettlement(ctx, valid.amountCents, valid.allocations);
}

function bindFinanceEvents(ctx, mount) {
  ctx.rowsTable.addEventListener("click", async (event) => {
    const button = event.target.closest("[data-settle]");
    if (!button) return;
    const entry = ctx.entries.find((row) => String(row.id) === button.dataset.settle);
    if (entry) await settleEntry(ctx, entry);
  });
  ctx.partnerSelect.addEventListener("change", () => loadEntries(ctx));
  ctx.directionSelect.addEventListener("change", () => ctx.reload());
  mount.querySelector('[data-role="refresh"]').addEventListener("click", () => ctx.reload());
  mount.querySelector('[data-role="submit"]').addEventListener("click", () => submitSettlement(ctx));
}

export async function financePage(mount) {
  const today = new Date().toISOString().slice(0, 10);
  mount.innerHTML = financePageHtml(today);
  const ctx = {
    mount,
    entries: [],
    accounts: [],
    partners: [],
    allocations: [],
    ...financeElements(mount),
  };
  ctx.reload = () => reloadFinance(ctx);
  bindFinanceEvents(ctx, mount);
  await ctx.reload();
}
