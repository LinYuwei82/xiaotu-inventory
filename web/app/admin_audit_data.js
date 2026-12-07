/* app/admin_audit_data.js：审计日志的查询加载、账户名缓存与导出按钮。
 * 由 admin_audit.js 拆出；请求路径与导出格式保持不变。
 */
import { showNotice } from "./core_state.js";
import { api } from "./core_api.js";
import { downloadCsv, downloadXlsx } from "./core_export.js";
import { auditRowsHtml } from "./admin_audit_view.js";

// 核销审计只存 account_id，页面尽量换成账户名；没有权限或取不到时退回 #id。
export function loadAuditAccountNames(accountNames) {
  api("GET", "/api/fund-accounts")
    .then((result) => {
      const rows = Array.isArray(result) ? result : result.rows || [];
      for (const account of rows) {
        accountNames.set(Number(account.id), account.name || account.code || "#" + account.id);
      }
    })
    .catch(() => {});
}

export async function loadAuditRows(state, refs, params, accountNames) {
  params.set("page", String(state.page));
  params.set("page_size", String(refs.pageSize));
  try {
    const result = await api("GET", "/api/audit-logs?" + params.toString());
    const total = Number(result.total || 0);
    state.pages = Math.max(1, Math.ceil(total / Number(result.page_size || refs.pageSize)));
    refs.info.textContent = "第 " + result.page + " / " + state.pages + " 页 · 共 " + total + " 条";
    refs.prevButton.disabled = result.page <= 1;
    refs.nextButton.disabled = result.page >= state.pages;
    refs.table.innerHTML = auditRowsHtml(result.items, accountNames);
  } catch (error) {
    showNotice(error.message, "error");
  }
}

export function bindAuditExports(mount, filterParams) {
  mount.querySelector('[data-role="export-csv"]').addEventListener("click", async () => {
    const params = filterParams();
    params.set("format", "csv");
    try {
      await downloadCsv("/api/audit-logs/export?" + params.toString());
      showNotice("已导出 CSV", "ok");
    } catch (error) {
      showNotice(error.message, "error");
    }
  });
  mount.querySelector('[data-role="export-xlsx"]').addEventListener("click", async () => {
    const params = filterParams();
    params.set("format", "xlsx");
    try {
      await downloadXlsx("/api/audit-logs/export?" + params.toString());
      showNotice("已导出 Excel", "ok");
    } catch (error) {
      showNotice(error.message, "error");
    }
  });
}
