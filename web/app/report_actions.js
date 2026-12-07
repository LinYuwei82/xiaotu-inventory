/* app/report_actions.js：报表页导出 CSV / Excel 与打印 / PDF 按钮的事件绑定。
 * 路径拼装全部委托给传入的查询函数，保持与页面筛选一致。
 */
import { showNotice } from "./core_state.js";
import { downloadCsv, downloadXlsx } from "./core_export.js";
import { exportPdfTarget, printTarget } from "./print.js";
import { reportPrintRoutes } from "./report_print_routes.js";

function reportDownloadRoutes(q, format) {
  const suffix = "&format=" + format;
  return [
    ["balance", () => "/api/reports/stock-balance" + q.balance() + suffix],
    ["ledger", () => "/api/reports/stock-ledger" + q.ledger() + suffix],
    ["flows", () => "/api/reports/goods-flow" + q.period() + suffix],
    ["summary", () => "/api/reports/inventory-summary" + q.period() + suffix],
    ["profit", () => "/api/reports/sales-profit" + q.period() + suffix],
    ["purchase-detail", () => "/api/reports/purchase-detail" + q.purchase() + suffix],
    [
      "purchase-summary",
      () => "/api/reports/purchase-summary" + q.purchase() + "&by=" + q.purchaseBy() + suffix,
    ],
    ["other-flow", () => "/api/reports/other-flow-summary" + q.otherFlow() + suffix],
    ["aging", () => "/api/reports/ar-ap-aging?direction=" + q.direction() + suffix],
    [
      "fund",
      () =>
        "/api/reports/fund-ledger" +
        q.period() +
        "&account_id=" +
        encodeURIComponent(q.fundAccount() || "0") +
        suffix,
    ],
    [
      "fund-balances",
      () => "/api/reports/fund-balances?as_of=" + encodeURIComponent(q.to()) + suffix,
    ],
  ];
}

async function downloadReport(button, path, format) {
  if (!button) return;
  button.addEventListener("click", async () => {
    try {
      const download = format === "csv" ? downloadCsv : downloadXlsx;
      await download(path());
      showNotice(format === "csv" ? "已导出 CSV" : "已导出 Excel", "ok");
    } catch (error) {
      showNotice(error.message, "error");
    }
  });
}

export function wireReportDownloads(mount, q, profitAllowed) {
  for (const format of ["csv", "xlsx"]) {
    const prefix = format === "csv" ? "export" : "excel";
    for (const [name, path] of reportDownloadRoutes(q, format)) {
      if (name === "profit" && !profitAllowed) continue;
      const button = mount.querySelector(`[data-role="${prefix}-${name}"]`);
      downloadReport(button, path, format);
    }
  }
}

function wireReportPrint(mount, role, pathFn) {
  const button = mount.querySelector(`[data-role="${role}"]`);
  if (!button) return;
  button.addEventListener("click", () => printTarget(pathFn()));
  const pdf = mount.querySelector(`[data-role="${role.replace(/^print-/, "pdf-")}"]`);
  if (pdf) pdf.addEventListener("click", () => exportPdfTarget(pathFn(), null));
}

export function wireReportPrints(mount, q, profitAllowed) {
  for (const [role, pathFn] of reportPrintRoutes(q)) {
    if (role === "print-profit" && !profitAllowed) continue;
    wireReportPrint(mount, role, pathFn);
  }
}
