/* app/salesreport_statement.js：往来对账单页面（应收/应付）。
 * 由 salesreport.js 拆出，供 pages.js 与入口共同加载。
 */
import { showNotice } from "./core_state.js";
import { escapeHtml } from "./core_format.js";
import { api } from "./core_api.js";
import { downloadCsv, downloadXlsx } from "./core_export.js";
import { exportPdfTarget, printTarget } from "./print.js";
import { renderStatement, statementPageHtml } from "./salesreport_statement_view.js";

function statementQuery(ctx, format) {
  return "/api/reports/statement?partner_key=" +
    encodeURIComponent(ctx.partnerSelect.value) +
    "&direction=" + ctx.directionSelect.value +
    "&from=" + encodeURIComponent(ctx.fromInput.value) +
    "&to=" + encodeURIComponent(ctx.toInput.value) +
    (format ? "&format=" + format : "");
}

function statementPrintPath(ctx) {
  return "/api/print/render?target_type=REPORT&target_key=statement&partner_key=" +
    encodeURIComponent(ctx.partnerSelect.value) +
    "&direction=" + ctx.directionSelect.value +
    "&from=" + encodeURIComponent(ctx.fromInput.value) +
    "&to=" + encodeURIComponent(ctx.toInput.value);
}

async function loadPartners(ctx) {
  const isPayable = ctx.directionSelect.value === "-1";
  const rows = await api("GET", isPayable ? "/api/suppliers" : "/api/customers");
  const previous = ctx.partnerSelect.value;
  const prefix = isPayable ? "S:" : "C:";
  ctx.partnerSelect.innerHTML = rows
    .filter((row) => row.status)
    .map((row) => `<option value="${prefix}${row.id}">${escapeHtml(row.code + " " + row.name)}</option>`)
    .join("");
  if (previous && [...ctx.partnerSelect.options].some((option) => option.value === previous)) {
    ctx.partnerSelect.value = previous;
  }
}

async function reloadStatement(ctx) {
  if (!ctx.partnerSelect.value) {
    showNotice("请先在客户或供应商档案中新增往来单位", "error");
    ctx.summaryTable.innerHTML = "";
    ctx.linesTable.innerHTML = "";
    return;
  }
  showNotice("");
  renderStatement(ctx, await api("GET", statementQuery(ctx)));
}

function requirePartner(ctx) {
  if (ctx.partnerSelect.value) return true;
  showNotice("请先选择往来单位", "error");
  return false;
}

async function exportStatement(ctx, format) {
  if (!requirePartner(ctx)) return;
  try {
    if (format === "csv") await downloadCsv(statementQuery(ctx, "csv"));
    else await downloadXlsx(statementQuery(ctx, "xlsx"));
    showNotice(format === "csv" ? "已导出 CSV" : "已导出 Excel", "ok");
  } catch (error) {
    showNotice(error.message, "error");
  }
}

function printStatement(ctx, pdf) {
  if (!requirePartner(ctx)) return;
  if (pdf) exportPdfTarget(statementPrintPath(ctx), null);
  else printTarget(statementPrintPath(ctx));
}

function statementElements(mount) {
  return {
    directionSelect: mount.querySelector('[data-role="direction"]'),
    partnerSelect: mount.querySelector('[data-role="partner"]'),
    fromInput: mount.querySelector('[data-role="from"]'),
    toInput: mount.querySelector('[data-role="to"]'),
    title: mount.querySelector('[data-role="title"]'),
    summaryTable: mount.querySelector('[data-role="summary"]'),
    linesTable: mount.querySelector('[data-role="lines"]'),
  };
}

export async function statementPage(mount) {
  const today = new Date().toISOString().slice(0, 10);
  mount.innerHTML = statementPageHtml(today);
  const ctx = { mount, ...statementElements(mount) };
  ctx.directionSelect.addEventListener("change", async () => {
    try {
      await loadPartners(ctx);
      await reloadStatement(ctx);
    } catch (error) {
      showNotice(error.message, "error");
    }
  });
  const reload = () => reloadStatement(ctx).catch((error) => showNotice(error.message, "error"));
  ctx.partnerSelect.addEventListener("change", reload);
  mount.querySelector('[data-role="refresh"]').addEventListener("click", reload);
  mount.querySelector('[data-role="export"]').addEventListener("click", () => exportStatement(ctx, "csv"));
  mount.querySelector('[data-role="excel"]').addEventListener("click", () => exportStatement(ctx, "xlsx"));
  mount.querySelector('[data-role="print"]').addEventListener("click", () => printStatement(ctx, false));
  mount.querySelector('[data-role="pdf"]').addEventListener("click", () => printStatement(ctx, true));
  await loadPartners(ctx);
  await reloadStatement(ctx);
}
