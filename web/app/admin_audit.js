/* app/admin_audit.js：审计日志页装配。
 * 字典与文案见 admin_audit_labels.js，摘要翻译见 admin_audit_detail.js，
 * 页面结构与行渲染见 admin_audit_view.js，加载与导出见 admin_audit_data.js。
 */
import { auditEntityOptionsHtml, auditPageHtml, auditFilterParams } from "./admin_audit_view.js";
import { bindAuditExports, loadAuditAccountNames, loadAuditRows } from "./admin_audit_data.js";

export { auditDetailText } from "./admin_audit_detail.js";

const FILTER_NAMES = ["from", "to", "entity", "entity_id", "actor", "client_ip", "request_id"];
const PAGE_SIZE = 50;

export async function auditPage(mount) {
  const state = { page: 1, pages: 1 };

  mount.innerHTML = auditPageHtml(auditEntityOptionsHtml());

  const form = mount.querySelector('[data-role="filters"]');
  const refs = {
    table: mount.querySelector('[data-role="table"]'),
    info: mount.querySelector('[data-role="page-info"]'),
    prevButton: mount.querySelector('[data-role="prev"]'),
    nextButton: mount.querySelector('[data-role="next"]'),
    pageSize: PAGE_SIZE,
  };
  const filterParams = () => auditFilterParams(form, FILTER_NAMES);
  const accountNames = new Map();
  loadAuditAccountNames(accountNames);

  async function reload() {
    await loadAuditRows(state, refs, filterParams(), accountNames);
  }

  form.addEventListener("submit", (event) => {
    event.preventDefault();
    state.page = 1;
    reload();
  });
  mount.querySelector('[data-role="reset"]').addEventListener("click", () => {
    for (const name of ["from", "to", "entity_id", "actor", "client_ip", "request_id"]) {
      form.querySelector('[data-field="' + name + '"]').value = "";
    }
    form.querySelector('[data-field="entity"]').value = "";
    state.page = 1;
    reload();
  });
  bindAuditExports(mount, filterParams);
  refs.prevButton.addEventListener("click", () => {
    if (state.page > 1) {
      state.page -= 1;
      reload();
    }
  });
  refs.nextButton.addEventListener("click", () => {
    if (state.page < state.pages) {
      state.page += 1;
      reload();
    }
  });

  await reload();
}
