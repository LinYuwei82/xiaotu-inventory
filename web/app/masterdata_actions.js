/* app/masterdata_actions.js：通用 CRUD 的新增/保存/取消与列表编辑、删除。
 * 由 masterdata.js 拆出；页面状态通过 ctx 传入。
 */
import { api } from "./core_api.js";
import { askConfirm } from "./core_dialog.js";
import { showNotice } from "./core_state.js";
import { loadOptions, openForm, readForm } from "./masterdata_form.js";

  function validateIntegerField(field, value) {
    const tooSmall = field.min !== undefined && value < field.min;
    const tooLarge = field.max !== undefined && value > field.max;
    if (Number.isInteger(value) && !tooSmall && !tooLarge) return "";
    const range =
      field.min !== undefined && field.max !== undefined
        ? "应在 " + field.min + "–" + field.max + " 之间"
        : "应为整数";
    return field.label + range;
  }

  function validateField(field, value) {
    if (field.required && !value) return field.label + "不能为空";
    if (field.type !== "int") return "";
    return validateIntegerField(field, value);
  }

  function validateForm(def, payload) {
    for (const field of def.fields) {
      const problem = validateField(field, payload[field.key]);
      if (problem) {
        showNotice(problem, "error");
        return false;
      }
    }
    if (def.beforeSave) {
      const problem = def.beforeSave(payload);
      if (problem) {
        showNotice(problem, "error");
        return false;
      }
    }
    return true;
  }

  async function saveForm(ctx, payload) {
    const def = ctx.def;
    let saved = null;
    if (ctx.editingId) {
      saved = await api("PUT", def.api + "/" + ctx.editingId, payload);
    } else {
      saved = await api("POST", def.api, payload);
    }
    if (def.afterSave) await def.afterSave(saved, payload, ctx.editingId);
    ctx.formCard.hidden = true;
    showNotice("");
    await ctx.reload();
  }

  async function submitForm(ctx) {
    const payload = readForm(ctx);
    if (!validateForm(ctx.def, payload)) return;
    try {
      await saveForm(ctx, payload);
    } catch (error) {
      showNotice(error.message, "error");
    }
  }

  export function bindFormActions(ctx) {
    ctx.mount.querySelector('[data-role="new"]').addEventListener("click", async () => {
      await loadOptions(ctx);
      openForm(ctx, null);
    });
    ctx.mount.querySelector('[data-role="cancel"]').addEventListener("click", () => {
      ctx.formCard.hidden = true;
    });
    ctx.mount.querySelector('[data-role="save"]').addEventListener("click", () => submitForm(ctx));
  }

  export function bindTableActions(ctx) {
    const def = ctx.def;
    ctx.table.addEventListener("click", async (event) => {
      const button = event.target.closest("button");
      if (!button) return;
      const row = event.target.closest("tr");
      const id = Number(row.dataset.id);
      if (button.dataset.role === "edit") {
        await loadOptions(ctx);
        openForm(ctx, ctx.rows.find((item) => item.id === id));
      } else if (button.dataset.role === "delete") {
        if (!(await askConfirm("确认删除这条记录？"))) return;
        try {
          await api("DELETE", def.api + "/" + id);
          await ctx.reload();
        } catch (error) {
          showNotice(error.message, "error");
        }
      }
    });
  }
