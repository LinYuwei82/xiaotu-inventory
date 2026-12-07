/* app/admin_user_actions.js：用户管理页的提交载荷构造与行操作请求。
 * 由 admin.js 拆出；接口路径、字段与确认文案保持不变。
 */
import { api } from "./core_api.js";
import { askConfirm } from "./core_dialog.js";
import { showNotice } from "./core_state.js";

// 返回 { method, path, payload } 或 { error }；校验文案仍由页面统一提示。
export function buildUserSaveRequest(form, mode, editing) {
  const field = (name) => form.querySelector('[data-field="' + name + '"]');
  if (mode === "password") {
    const password = field("password").value;
    if (!password) return { error: "口令不能为空" };
    return {
      method: "PUT",
      path: "/api/users/" + editing.id,
      payload: {
        username: editing.username,
        display_name: editing.display_name,
        role: editing.role,
        active: editing.active,
        password: password,
      },
    };
  }
  const payload = {
    username: field("username").value.trim(),
    display_name: field("display_name").value.trim(),
    role: field("role").value,
    active: field("active").checked,
  };
  if (!payload.username) return { error: "用户名不能为空" };
  if (mode === "create") {
    payload.password = field("password").value;
    if (!payload.password) return { error: "请填写初始口令" };
    return { method: "POST", path: "/api/users", payload };
  }
  return { method: "PUT", path: "/api/users/" + editing.id, payload };
}

// 提交表单；成功返回空串，校验失败返回错误文案。
export async function saveUserForm(form, mode, editing) {
  const request = buildUserSaveRequest(form, mode, editing);
  if (request.error) return request.error;
  await api(request.method, request.path, request.payload);
  return "";
}

export function userRowFromEvent(rows, event) {
  const tr = event.target.closest("tr");
  if (!tr) return null;
  return rows.find((item) => item.id === Number(tr.dataset.id)) || null;
}

// 列表按钮委托：编辑/改密交给页面，启停/删除走接口后刷新。
export function bindUserTableActions(table, getRows, handlers) {
  table.addEventListener("click", async (event) => {
    const button = event.target.closest("button");
    if (!button || button.disabled) return;
    const row = userRowFromEvent(getRows(), event);
    if (!row) return;
    const action = button.dataset.role;
    if (action === "edit") {
      handlers.edit(row);
      return;
    }
    if (action === "password") {
      handlers.password(row);
      return;
    }
    try {
      if (await runUserTableAction(action, row)) await handlers.reload();
    } catch (error) {
      showNotice(error.message, "error");
    }
  });
}

// 行内启停/删除；返回 true 表示需要刷新列表。
export async function runUserTableAction(action, row) {
  if (action === "toggle") {
    await api("PUT", "/api/users/" + row.id, {
      username: row.username,
      display_name: row.display_name,
      role: row.role,
      active: !row.active,
    });
    return true;
  }
  if (action === "delete") {
    if (!(await askConfirm("确认删除用户 " + row.username + "？该账号会立即退出登录。"))) {
      return false;
    }
    await api("DELETE", "/api/users/" + row.id);
    return true;
  }
  return false;
}
