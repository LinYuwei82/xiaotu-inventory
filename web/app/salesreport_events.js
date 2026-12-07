/* app/salesreport_events.js：销售报表维度、筛选、分页、导出与打印事件。 */
import { showNotice } from "./core_state.js";
import { withQuery } from "./core_api.js";
import { downloadCsv, downloadXlsx } from "./core_export.js";
import { exportPdfTarget, printTarget } from "./print.js";
import { salesQuery } from "./salesreport_data.js";

function resetSalesPage(ctx) {
  ctx.page = 1;
  ctx.reload().catch((error) => showNotice(error.message, "error"));
}

function setSalesDimension(ctx, next) {
  if (ctx.dimension === next) return;
  ctx.dimension = next;
  ctx.page = 1;
  ctx.dimCustomer.classList.toggle("active", next === "customer");
  ctx.dimSalesperson.classList.toggle("active", next === "salesperson");
  ctx.reload().catch((error) => showNotice(error.message, "error"));
}

async function exportSalesSummary(ctx, format) {
  try {
    const download = format === "csv" ? downloadCsv : downloadXlsx;
    await download("/api/reports/sales-summary" + salesQuery(ctx, "&format=" + format));
    showNotice(format === "csv" ? "已导出 CSV" : "已导出 Excel", "ok");
  } catch (error) {
    showNotice(error.message, "error");
  }
}

export function bindSalesReportEvents(ctx) {
  ctx.dimCustomer.addEventListener("click", () => setSalesDimension(ctx, "customer"));
  ctx.dimSalesperson.addEventListener("click", () => setSalesDimension(ctx, "salesperson"));
  for (const input of [
    ctx.fromInput,
    ctx.toInput,
    ctx.customerSelect,
    ctx.salespersonSelect,
    ctx.itemSelect,
    ctx.warehouseSelect,
  ]) {
    input.addEventListener("change", () => resetSalesPage(ctx));
  }

  const targetKey = () =>
    ctx.dimension === "salesperson" ? "sales-salesperson" : "sales-customer";
  const renderPath = () =>
    withQuery("/api/print/render?target_type=REPORT&target_key=" + targetKey(), salesQuery(ctx));
  ctx.mount.querySelector('[data-role="refresh"]').addEventListener("click", () => resetSalesPage(ctx));
  ctx.mount.querySelector('[data-role="export"]').addEventListener("click", () => exportSalesSummary(ctx, "csv"));
  ctx.mount.querySelector('[data-role="excel"]').addEventListener("click", () => exportSalesSummary(ctx, "xlsx"));
  ctx.mount.querySelector('[data-role="print"]').addEventListener("click", () => printTarget(renderPath()));
  ctx.mount.querySelector('[data-role="pdf"]').addEventListener("click", () => exportPdfTarget(renderPath(), null));
}

export function changeSalesPage(ctx, next) {
  ctx.page = next;
  ctx.reload().catch((error) => showNotice(error.message, "error"));
}
