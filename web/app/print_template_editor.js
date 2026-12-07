/* app/print_template_editor.js：模板编辑器的表单填充、布局提示、列同步与保存请求体。 */
import { showNotice } from "./core_state.js";
import { printColumnsHtml } from "./print_template_view.js";
import {
  PRINT_PAPER_PRESETS,
  builtinPrintColumns,
  printPageDimensions,
  printPaperPresetKey,
  splitTarget,
} from "./print_template_model.js";

export function updatePrintCustomSize(ctx) {
  const preset = PRINT_PAPER_PRESETS[ctx.pageSizeSelect.value];
  if (preset) {
    ctx.paperWidthInput.value = preset.width;
    ctx.paperHeightInput.value = preset.height;
    // 针式预设默认走连续纸，避免和 A4 的按纸宽缩放混在一起。
    ctx.paperKindSelect.value = "CONTINUOUS";
  } else if (ctx.pageSizeSelect.value === "A4" || ctx.pageSizeSelect.value === "A5") {
    ctx.paperKindSelect.value = "SHEET";
  }
  const custom = ctx.pageSizeSelect.value === "CUSTOM";
  for (const field of ctx.customSizeFields) field.hidden = !custom;
  updatePrintLayoutHint(ctx);
}

function layoutWidthHint(ctx, printable, tableWidth) {
  const continuous = ctx.paperKindSelect.value === "CONTINUOUS";
  const scaleMode = ctx.scaleModeSelect.value;
  let text = `可打印宽 ${printable}mm，当前可见列合计 ${tableWidth}mm。`;
  if (continuous) {
    text += " 连续纸固定原始尺寸与套打位置，不参与缩放。";
    if (tableWidth > printable) {
      text += ` 超出 ${tableWidth - printable}mm，请调整纸宽或精简列。`;
    }
  } else if (scaleMode === "ORIGINAL") {
    text += " 原始尺寸";
    text += tableWidth > printable
      ? `，超出 ${tableWidth - printable}mm，打印/导出前会提示改横向或精简列。`
      : "，不会缩放。";
  } else if (tableWidth > printable) {
    const scale = Math.max(10, Math.floor((printable * 100) / tableWidth));
    const font = ((Number(ctx.fontInput.value || 10) * scale) / 100).toFixed(1);
    text += ` 将按 ${scale}% 缩放，字号约 ${font}pt`;
    text += Number(font) < 7 ? "，低于 7pt，建议改横向或精简列。" : "。";
  } else {
    text += " 宽度足够，按 100% 输出。";
  }
  return text;
}

export function updatePrintLayoutHint(ctx) {
  if (!ctx.layoutHint) return;
  const { width } = printPageDimensions(ctx);
  const margin = Number(ctx.marginInput.value || 0);
  const printable = Math.max(0, width - margin * 2);
  const tableWidth = ctx.editingColumns
    .filter((column) => column.visible)
    .reduce((sum, column) => sum + (Number(column.width_mm) || 18), 0);
  let text = layoutWidthHint(ctx, printable, tableWidth);
  if (ctx.showPageNoInput && ctx.showPageNoInput.checked) {
    text += " 页码随打印引擎而定；网络版可在浏览器打印对话框勾选页眉和页脚。";
  }
  ctx.layoutHint.textContent = text;
}

export function renderPrintColumns(ctx) {
  const parts = splitTarget(ctx.editorTarget.value);
  const target = ctx.targets.find((item) => item.type === parts.type && item.key === parts.key);
  const defs = target ? target.columns : [];
  ctx.columnsTable.innerHTML = printColumnsHtml(ctx.editingColumns, defs);
}

export function syncPrintColumnsFromDom(ctx) {
  const rows = ctx.columnsTable.querySelectorAll("tbody tr[data-index]");
  rows.forEach((row, index) => {
    const column = ctx.editingColumns[index];
    if (!column) return;
    column.visible = row.querySelector('[data-role="col-visible"]').checked;
    column.width_mm = Number(row.querySelector('[data-role="col-width"]').value || 0);
    column.align = row.querySelector('[data-role="col-align"]').value;
    column.font_size_pt = Number(row.querySelector('[data-role="col-font"]').value || 0);
    column.bold = row.querySelector('[data-role="col-bold"]').checked;
  });
}

function editorField(template, key, fallback) {
  return template ? template[key] : fallback;
}

function editorTargetValue(ctx, template) {
  if (template) return template.target_type + "|" + template.target_key;
  if (ctx.filterSelect.value) return ctx.filterSelect.value;
  const first = ctx.targets[0];
  return first ? first.type + "|" + first.key : "";
}

function fillEditorFields(ctx, template) {
  ctx.editorTitle.textContent = template ? "编辑模板" : "新建模板";
  ctx.editorTarget.disabled = !!template;
  ctx.nameInput.value = editorField(template, "name", "");
  ctx.codeInput.value = editorField(template, "code", "");
  ctx.editorTarget.value = editorTargetValue(ctx, template);
  ctx.pageSizeSelect.value = template ? printPaperPresetKey(template) : "A4";
  ctx.orientationSelect.value = editorField(template, "orientation", "PORTRAIT");
  ctx.marginInput.value = editorField(template, "margin_mm", 12);
  ctx.fontInput.value = editorField(template, "font_size_pt", 10);
  ctx.paperWidthInput.value = editorField(template, "paper_width_mm", 0);
  ctx.paperHeightInput.value = editorField(template, "paper_height_mm", 0);
  ctx.headerInput.value = editorField(template, "header_text", "");
  ctx.footerInput.value = editorField(template, "footer_text", "");
  ctx.showPageNoInput.checked = editorField(template, "show_page_no", true);
  ctx.isDefaultInput.checked = editorField(template, "is_default", false);
  ctx.activeInput.checked = editorField(template, "active", true);
  updatePrintCustomSize(ctx);
  ctx.paperKindSelect.value = template
    ? template.paper_kind || "SHEET"
    : ctx.paperKindSelect.value;
  ctx.scaleModeSelect.value = template ? template.scale_mode || "FIT_WIDTH" : "FIT_WIDTH";
}

export function openPrintTemplateEditor(ctx, template) {
  ctx.editing = template;
  ctx.editorCard.hidden = false;
  fillEditorFields(ctx, template);
  if (template) {
    ctx.editingColumns = template.columns.map((column) => ({ ...column }));
  } else {
    const parts = splitTarget(ctx.editorTarget.value);
    ctx.editingColumns = builtinPrintColumns(ctx.targets, parts.type, parts.key);
  }
  renderPrintColumns(ctx);
  updatePrintLayoutHint(ctx);
  ctx.editorCard.scrollIntoView({ behavior: "smooth", block: "start" });
}

export function closePrintTemplateEditor(ctx) {
  ctx.editing = null;
  ctx.editorCard.hidden = true;
}

function validateEditor(ctx, parts) {
  if (!parts.type || !parts.key) {
    showNotice("请选择打印目标", "error");
    return false;
  }
  if (!ctx.nameInput.value.trim() || !ctx.codeInput.value.trim()) {
    showNotice("请填写模板名称与编码", "error");
    return false;
  }
  return true;
}

function printTemplateColumnsBody(columns) {
  return columns.map((column) => ({
    column_key: column.column_key,
    visible: column.visible,
    width_mm: Number(column.width_mm) || 0,
    align: column.align,
    font_size_pt: Number(column.font_size_pt) || 0,
    bold: column.bold,
  }));
}

export function printTemplateBody(ctx) {
  syncPrintColumnsFromDom(ctx);
  const parts = splitTarget(ctx.editorTarget.value);
  if (!validateEditor(ctx, parts)) return null;
  const paperPreset = PRINT_PAPER_PRESETS[ctx.pageSizeSelect.value];
  return {
    name: ctx.nameInput.value.trim(),
    code: ctx.codeInput.value.trim(),
    target_type: parts.type,
    target_key: parts.key,
    page_size: paperPreset ? "CUSTOM" : ctx.pageSizeSelect.value,
    orientation: ctx.orientationSelect.value,
    paper_kind: ctx.paperKindSelect.value,
    scale_mode: ctx.scaleModeSelect.value,
    paper_width_mm: paperPreset ? paperPreset.width : Number(ctx.paperWidthInput.value || 0),
    paper_height_mm: paperPreset ? paperPreset.height : Number(ctx.paperHeightInput.value || 0),
    margin_mm: Number(ctx.marginInput.value || 0),
    font_size_pt: Number(ctx.fontInput.value || 10),
    header_text: ctx.headerInput.value,
    footer_text: ctx.footerInput.value,
    show_page_no: ctx.showPageNoInput.checked,
    is_default: ctx.isDefaultInput.checked,
    active: ctx.activeInput.checked,
    columns: printTemplateColumnsBody(ctx.editingColumns),
  };
}
