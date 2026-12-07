/* app/admin_user_view.js：用户管理页的静态结构与行/表单 HTML。
 * 由 admin.js 拆出；保持原有 data-role 与中文文案不变。
 */
import { escapeHtml } from "./core_format.js";
import { USER_ROLES } from "./stock.js";

export function roleLabel(code) {
  const role = USER_ROLES.find((item) => item.value === code);
  return role ? role.label : code;
}

// 内置管理员是单机版与命令行重置口令的兜底入口，服务端不允许改角色、停用或删除。
// 这里把这些限制直接摆在界面上，而不是等提交后报错。
export function isBuiltinAdmin(row) {
  return row.username === "admin";
}

export function userPageHtml(canWrite) {
  return `
      <div class="page-head">
        <div>
          <h2>用户</h2>
          <p class="page-sub">账号、角色与口令。内置管理员 admin 不能改名、停用、删除或降级。</p>
        </div>
        ${canWrite ? '<button class="btn primary" data-role="new">新建用户</button>' : ""}
      </div>
      <div class="card" data-role="form-card" hidden>
        <form class="grid-form" data-role="form"></form>
        <div class="form-actions">
          <button class="btn primary" type="button" data-role="save">保存</button>
          <button class="btn" type="button" data-role="cancel">取消</button>
        </div>
      </div>
      <div class="card"><table class="table" data-role="table"></table></div>`;
}

function roleOptionsHtml(selected) {
  return USER_ROLES.map(
    (role) =>
      `<option value="${role.value}" ${
        role.value === selected ? "selected" : ""
      }>${role.label}</option>`
  ).join("");
}

export function userFormHtml(row, locked) {
  return `
        <label class="field"><span>用户名 *</span>
          <input type="text" data-field="username" value="${escapeHtml(
            row ? row.username : ""
          )}" ${locked ? "disabled" : ""} required />
        </label>
        <label class="field"><span>显示名</span>
          <input type="text" data-field="display_name" value="${escapeHtml(
            row ? row.display_name : ""
          )}" />
        </label>
        <label class="field"><span>角色</span>
          <select data-field="role" ${locked ? "disabled" : ""}>${roleOptionsHtml(
    row ? row.role : "viewer"
  )}</select>
        </label>
        <label class="checkbox">
          <input type="checkbox" data-field="active" ${
            !row || row.active ? "checked" : ""
          } ${locked ? "disabled" : ""} /> 启用
        </label>
        ${
          row
            ? ""
            : `<label class="field"><span>初始口令 *</span>
                 <input type="password" data-field="password" autocomplete="new-password" required />
               </label>`
        }
        ${
          locked
            ? '<p class="page-sub">内置管理员只能修改显示名与口令：角色固定为管理员，账号不能停用或删除。</p>'
            : ""
        }`;
}

export function userPasswordFormHtml(row) {
  return `
        <label class="field"><span>为 ${escapeHtml(row.username)} 设置新口令（8–128 个字符）</span>
          <input type="password" data-field="password" autocomplete="new-password" required />
        </label>`;
}

function userRowActionsHtml(row, builtin, canWrite) {
  if (!canWrite) return "";
  const lockTitle = builtin ? ' title="内置管理员不能停用、删除或降级"' : "";
  if (builtin) {
    return `<button class="link" data-role="edit">编辑</button>
               <button class="link" data-role="password">重置口令</button>
               <button class="link" disabled${lockTitle}>${row.active ? "停用" : "启用"}</button>
               <button class="link danger" disabled${lockTitle}>删除</button>`;
  }
  return `<button class="link" data-role="edit">编辑</button>
               <button class="link" data-role="password">重置口令</button>
               <button class="link" data-role="toggle">${row.active ? "停用" : "启用"}</button>
               <button class="link danger" data-role="delete">删除</button>`;
}

function userStatusHtml(row, builtin) {
  if (builtin) {
    return `${row.active ? "启用" : "停用"}<br /><span class="page-sub">内置账号，不可停用或删除</span>`;
  }
  return row.active ? "启用" : "停用";
}

export function userTableHtml(rows, canWrite) {
  if (!rows.length) {
    return '<tbody><tr><td class="empty">暂无用户</td></tr></tbody>';
  }
  const body = rows
    .map((row) => {
      const builtin = isBuiltinAdmin(row);
      const actions = userRowActionsHtml(row, builtin, canWrite);
      const status = userStatusHtml(row, builtin);
      return `<tr data-id="${row.id}">
            <td>${escapeHtml(row.username)}</td>
            <td>${escapeHtml(row.display_name)}</td>
            <td>${escapeHtml(roleLabel(row.role))}</td>
            <td>${status}</td>
            <td>${escapeHtml(row.updated_at || row.created_at)}</td>
            <td class="actions">${actions}</td>
          </tr>`;
    })
    .join("");
  return `<thead><tr><th>用户名</th><th>显示名</th><th>角色</th><th>状态</th><th>最后修改</th><th class="actions">操作</th></tr></thead><tbody>${body}</tbody>`;
}
