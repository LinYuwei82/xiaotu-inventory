/* app/masterdata_category.js：商品分类树页面（最多三层）。
 * 由 masterdata.js 拆出，供 pages.js 与入口共同加载。
 */
import { can, showNotice } from "./core_state.js";
import { askConfirm } from "./core_dialog.js";
import { api } from "./core_api.js";
import {
  categoryTableHtml,
  ensureCurrentCategoryParent,
  fillCategoryParents,
  itemCategoryPageHtml,
} from "./masterdata_category_view.js";

function categoryElements(mount) {
  return {
    formCard: mount.querySelector('[data-role="form-card"]'),
    parentSelect: mount.querySelector('[data-role="parent"]'),
    nameInput: mount.querySelector('[data-role="name"]'),
    sortInput: mount.querySelector('[data-role="sort"]'),
    statusInput: mount.querySelector('[data-role="status"]'),
    table: mount.querySelector('[data-role="table"]'),
  };
}

function openCategoryForm(ctx, row, parentId) {
  ctx.editingId = row ? row.id : 0;
  const parents = fillCategoryParents(ctx.parentSelect, ctx.rows, row);
  ensureCurrentCategoryParent(ctx.parentSelect, parents, row);
  if (row) ctx.parentSelect.value = String(row.parent_id);
  else ctx.parentSelect.value = String(parentId || 0);
  ctx.nameInput.value = row ? row.name : "";
  ctx.sortInput.value = row ? row.sort_order : 0;
  ctx.statusInput.checked = row ? row.status : true;
  ctx.formCard.hidden = false;
  ctx.nameInput.focus();
}

function categoryPayload(ctx) {
  return {
    parent_id: Number(ctx.parentSelect.value || 0),
    name: ctx.nameInput.value.trim(),
    sort_order: Number(ctx.sortInput.value || 0),
    status: ctx.statusInput.checked,
  };
}

async function saveCategory(ctx) {
  const payload = categoryPayload(ctx);
  if (!payload.name) {
    showNotice("分类名称不能为空", "error");
    return;
  }
  try {
    if (ctx.editingId) await api("PUT", "/api/item-categories/" + ctx.editingId, payload);
    else await api("POST", "/api/item-categories", payload);
    ctx.formCard.hidden = true;
    showNotice("");
    await ctx.reload();
  } catch (error) {
    showNotice(error.message, "error");
  }
}

async function deleteCategory(ctx, row) {
  if (!(await askConfirm("确认删除分类「" + row.name + "」？"))) return;
  try {
    await api("DELETE", "/api/item-categories/" + row.id);
    await ctx.reload();
  } catch (error) {
    showNotice(error.message, "error");
  }
}

async function runCategoryAction(ctx, button, row) {
  if (button.dataset.role === "edit") openCategoryForm(ctx, row);
  else if (button.dataset.role === "add-child") openCategoryForm(ctx, null, row.id);
  else if (button.dataset.role === "delete") await deleteCategory(ctx, row);
}

function bindCategoryEvents(ctx) {
  ctx.mount.querySelector('[data-role="new"]').addEventListener("click", () => openCategoryForm(ctx, null));
  ctx.mount.querySelector('[data-role="refresh"]').addEventListener("click", () => ctx.reload());
  ctx.mount.querySelector('[data-role="cancel"]').addEventListener("click", () => {
    ctx.formCard.hidden = true;
  });
  ctx.mount.querySelector('[data-role="save"]').addEventListener("click", () => saveCategory(ctx));
  ctx.table.addEventListener("click", async (event) => {
    const button = event.target.closest("button");
    if (!button) return;
    const id = Number(event.target.closest("tr").dataset.id);
    const row = ctx.rows.find((item) => item.id === id);
    if (!row) return;
    await runCategoryAction(ctx, button, row);
  });
}

// 商品分类树：数据库不限层，界面按产品约定只允许建到第三层。
export async function itemCategoryPage(mount) {
  const ctx = { mount, rows: [], editingId: 0, writable: can("item.write") };
  mount.innerHTML = itemCategoryPageHtml(ctx.writable);
  Object.assign(ctx, categoryElements(mount));
  ctx.renderTable = () => {
    ctx.table.innerHTML = categoryTableHtml(ctx.rows, ctx.writable);
  };
  ctx.reload = async () => {
    ctx.rows = await api("GET", "/api/item-categories");
    ctx.renderTable();
  };
  bindCategoryEvents(ctx);
  await ctx.reload();
}
