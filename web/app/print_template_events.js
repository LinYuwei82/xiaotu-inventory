/* app/print_template_events.js：打印模板编辑器与列表的事件处理。 */
import { api } from "./core_api.js";
import { askConfirm } from "./core_dialog.js";
import { showNotice } from "./core_state.js";
import { printTemplateListHtml } from "./print_template_view.js";
import { builtinPrintColumns, printTargetLabel, splitTarget } from "./print_template_model.js";
import {
  closePrintTemplateEditor,
  openPrintTemplateEditor,
  printTemplateBody,
  renderPrintColumns,
  syncPrintColumnsFromDom,
  updatePrintCustomSize,
  updatePrintLayoutHint,
} from "./print_template_editor.js";

export function renderPrintTemplateList(ctx) {
  const filtered = ctx.filterSelect.value
    ? ctx.templates.filter(
        (template) =>
          template.target_type + "|" + template.target_key === ctx.filterSelect.value
      )
    : ctx.templates;
  ctx.listTable.innerHTML = printTemplateListHtml(filtered, (type, key) =>
    printTargetLabel(ctx.targets, type, key)
  );
}

export async function reloadPrintTemplates(ctx) {
  ctx.templates = await api("GET", "/api/print-templates");
  renderPrintTemplateList(ctx);
}

async function savePrintTemplate(ctx) {
  const body = printTemplateBody(ctx);
  if (!body) return;
  try {
    if (ctx.editing) {
      body.version = ctx.editing.version;
      await api("PUT", "/api/print-templates/" + ctx.editing.id, body);
      showNotice("模板已保存", "ok");
    } else {
      await api("POST", "/api/print-templates", body);
      showNotice("模板已创建", "ok");
    }
    closePrintTemplateEditor(ctx);
    await reloadPrintTemplates(ctx);
  } catch (error) {
    showNotice(error.message, "error");
  }
}

function movePrintColumn(ctx, index, role) {
  if (role === "col-up" && index > 0) {
    [ctx.editingColumns[index - 1], ctx.editingColumns[index]] = [
      ctx.editingColumns[index],
      ctx.editingColumns[index - 1],
    ];
  } else if (role === "col-down" && index < ctx.editingColumns.length - 1) {
    [ctx.editingColumns[index + 1], ctx.editingColumns[index]] = [
      ctx.editingColumns[index],
      ctx.editingColumns[index + 1],
    ];
  } else {
    return;
  }
  renderPrintColumns(ctx);
}

async function handleTemplateListClick(ctx, event) {
  const button = event.target.closest("button");
  if (!button) return;
  const id = Number(event.target.closest("tr").dataset.id);
  const template = ctx.templates.find((item) => item.id === id);
  if (!template) return;
  try {
    if (button.dataset.role === "edit") {
      openPrintTemplateEditor(ctx, template);
    } else if (button.dataset.role === "default") {
      await api("POST", "/api/print-templates/" + id + "/default");
      showNotice("已设为默认模板", "ok");
      await reloadPrintTemplates(ctx);
    } else if (button.dataset.role === "delete") {
      const confirmed = await askConfirm(
        "确认删除模板「" + template.name + "」？删除后该目标回退到内置默认。"
      );
      if (!confirmed) return;
      await api("DELETE", "/api/print-templates/" + id);
      if (ctx.editing && ctx.editing.id === id) closePrintTemplateEditor(ctx);
      showNotice("模板已删除", "ok");
      await reloadPrintTemplates(ctx);
    }
  } catch (error) {
    showNotice(error.message, "error");
  }
}

function bindEditorInputs(ctx) {
  ctx.editorTarget.addEventListener("change", () => {
    if (ctx.editing) return;
    const parts = splitTarget(ctx.editorTarget.value);
    ctx.editingColumns = builtinPrintColumns(ctx.targets, parts.type, parts.key);
    renderPrintColumns(ctx);
  });
  ctx.pageSizeSelect.addEventListener("change", () => updatePrintCustomSize(ctx));
  for (const select of [ctx.orientationSelect, ctx.paperKindSelect, ctx.scaleModeSelect]) {
    select.addEventListener("change", () => updatePrintLayoutHint(ctx));
  }
  for (const input of [ctx.marginInput, ctx.fontInput, ctx.paperWidthInput, ctx.paperHeightInput]) {
    input.addEventListener("input", () => updatePrintLayoutHint(ctx));
  }
  if (ctx.showPageNoInput) {
    ctx.showPageNoInput.addEventListener("change", () => updatePrintLayoutHint(ctx));
  }
  const syncColumns = () => {
    syncPrintColumnsFromDom(ctx);
    updatePrintLayoutHint(ctx);
  };
  ctx.columnsTable.addEventListener("input", syncColumns);
  ctx.columnsTable.addEventListener("change", syncColumns);
}

function bindColumnButtons(ctx) {
  ctx.columnsTable.addEventListener("click", (event) => {
    const button = event.target.closest("button");
    if (!button) return;
    const row = event.target.closest("tr");
    const index = Number(row.dataset.index);
    syncPrintColumnsFromDom(ctx);
    movePrintColumn(ctx, index, button.dataset.role);
  });
}

export function bindPrintTemplateEvents(ctx) {
  bindEditorInputs(ctx);
  bindColumnButtons(ctx);
  ctx.mount.querySelector('[data-role="save"]').addEventListener("click", () => savePrintTemplate(ctx));
  ctx.mount.querySelector('[data-role="cancel"]').addEventListener("click", () => closePrintTemplateEditor(ctx));
  ctx.mount.querySelector('[data-role="copy-default"]').addEventListener("click", () => {
    syncPrintColumnsFromDom(ctx);
    const parts = splitTarget(ctx.editorTarget.value);
    ctx.editingColumns = builtinPrintColumns(ctx.targets, parts.type, parts.key);
    renderPrintColumns(ctx);
    showNotice("已按内置默认重置列", "ok");
  });
  ctx.listTable.addEventListener("click", (event) => handleTemplateListClick(ctx, event));
  ctx.filterSelect.addEventListener("change", () => renderPrintTemplateList(ctx));
  ctx.mount.querySelector('[data-role="refresh"]').addEventListener("click", () => {
    reloadPrintTemplates(ctx).catch((error) => showNotice(error.message, "error"));
  });
  ctx.mount.querySelector('[data-role="new"]').addEventListener("click", () => openPrintTemplateEditor(ctx, null));
}
