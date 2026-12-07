/* app/admin_audit_view.js：审计日志页的结构、筛选参数与行渲染。
 * 由 admin_audit.js 拆出；保持原有 data-role 与中文文案不变。
 */
import { escapeHtml } from "./core_format.js";
import { AUDIT_ENTITIES, auditActionLabel, auditEntityLabel } from "./admin_audit_labels.js";
import { auditDetailText } from "./admin_audit_detail.js";

export function auditEntityOptionsHtml() {
  return AUDIT_ENTITIES.map(
    ([value, label]) => `<option value="${value}">${label}</option>`
  ).join("");
}

export function auditPageHtml(entityOptions) {
  return `
      <div class="page-head">
        <div>
          <h2>审计日志</h2>
          <p class="page-sub">只读记录：谁在何时对什么对象做了什么</p>
        </div>
      </div>
      <div class="card">
        <form class="grid-form" data-role="filters">
          <label class="field"><span>开始日期</span><input type="date" data-field="from" /></label>
          <label class="field"><span>结束日期</span><input type="date" data-field="to" /></label>
          <label class="field"><span>对象类型</span><select data-field="entity">${entityOptions}</select></label>
          <label class="field"><span>对象 id</span><input type="number" min="0" step="1" data-field="entity_id" /></label>
          <label class="field"><span>操作人</span><input type="text" data-field="actor" placeholder="用户名" /></label>
          <label class="field"><span>来源 IP</span><input type="text" data-field="client_ip" placeholder="如 192.168.1.20" /></label>
          <label class="field"><span>请求号</span><input type="text" data-field="request_id" placeholder="排障用请求标识" /></label>
          <div class="form-actions">
            <button class="btn primary" type="submit">查询</button>
            <button class="btn" type="button" data-role="reset">重置</button>
          </div>
        </form>
      </div>
      <div class="card">
        <table class="table" data-role="table"></table>
        <div class="form-actions">
          <button class="btn" type="button" data-role="prev">上一页</button>
          <span class="page-sub" data-role="page-info"></span>
          <button class="btn" type="button" data-role="next">下一页</button>
          <button class="btn" type="button" data-role="export-csv">导出 CSV</button>
          <button class="btn" type="button" data-role="export-xlsx">导出 Excel</button>
        </div>
      </div>`;
}

export function auditFilterParams(form, filterNames) {
  const params = new URLSearchParams();
  for (const name of filterNames) {
    const value = form.querySelector('[data-field="' + name + '"]').value.trim();
    if (value) params.set(name, value);
  }
  return params;
}

export function auditRowsHtml(items, accountNames) {
  if (!items.length) {
    return '<tbody><tr><td class="empty">没有符合条件的记录</td></tr></tbody>';
  }
  return `<thead><tr><th>时间</th><th>操作人</th><th>对象</th><th>对象 id</th><th>动作</th><th>来源 IP</th><th>请求号</th><th>摘要</th></tr></thead><tbody>${items
    .map(
      (row) => `<tr>
              <td>${escapeHtml(row.at)}</td>
              <td>${escapeHtml(row.actor)}</td>
              <td>${escapeHtml(auditEntityLabel(row.entity))}${
        row.entity_no ? " " + escapeHtml(row.entity_no) : ""
      }</td>
              <td>${row.entity_id || "—"}</td>
              <td>${escapeHtml(auditActionLabel(row))}</td>
              <td>${row.client_ip ? escapeHtml(row.client_ip) : "—"}</td>
              <td>${row.request_id ? escapeHtml(row.request_id) : "—"}</td>
              <td class="audit-detail"><span class="audit-detail-text">${escapeHtml(
                auditDetailText(row, accountNames)
              )}</span></td>
            </tr>`
    )
    .join("")}</tbody>`;
}
