/* app/admin.js：用户管理页。
 * 由原 web/app.js 按职责拆出；页面结构见 admin_user_view.js，提交与行操作见
 * admin_user_actions.js，审计日志与系统参数见 admin_audit.js / admin_settings.js。
 */
import { showNotice } from "./core_state.js";
import { api } from "./core_api.js";
import { userPageHtml, userFormHtml, userPasswordFormHtml, userTableHtml, isBuiltinAdmin } from "./admin_user_view.js";
import { bindUserTableActions, saveUserForm } from "./admin_user_actions.js";

export { roleLabel, isBuiltinAdmin } from "./admin_user_view.js";

export async function userPage(mount, ui) {
  const canWrite = ui.can("user.write");
  let rows = [];
  let editing = null;
  let mode = "create";

  mount.innerHTML = userPageHtml(canWrite);

  const formCard = mount.querySelector('[data-role="form-card"]');
  const form = mount.querySelector('[data-role="form"]');
  const table = mount.querySelector('[data-role="table"]');

  function openEditor(row, nextMode) {
    editing = row || null;
    mode = nextMode;
    form.innerHTML =
      nextMode === "password"
        ? userPasswordFormHtml(row)
        : userFormHtml(row, row ? isBuiltinAdmin(row) : false);
    formCard.hidden = false;
  }

  async function reload() {
    rows = await api("GET", "/api/users");
    table.innerHTML = userTableHtml(rows, canWrite);
  }

  const newButton = mount.querySelector('[data-role="new"]');
  if (newButton) {
    newButton.addEventListener("click", () => openEditor(null, "create"));
  }
  mount.querySelector('[data-role="cancel"]').addEventListener("click", () => {
    formCard.hidden = true;
  });

  mount.querySelector('[data-role="save"]').addEventListener("click", async () => {
    try {
      const error = await saveUserForm(form, mode, editing);
      if (error) {
        showNotice(error, "error");
        return;
      }
      formCard.hidden = true;
      showNotice("");
      await reload();
    } catch (error) {
      showNotice(error.message, "error");
    }
  });

  bindUserTableActions(table, () => rows, {
    edit: (row) => openEditor(row, "edit"),
    password: (row) => openEditor(row, "password"),
    reload,
  });

  await reload();
}
