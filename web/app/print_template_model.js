/* app/print_template_model.js：打印目标、内置列与纸张尺寸等纯状态转换。 */
import { escapeHtml } from "./core_format.js";

export const PRINT_PAPER_PRESETS = {
  "241x140": { width: 241, height: 140 },
  "241x93": { width: 241, height: 93 },
};

export function splitTarget(value) {
  const index = value.indexOf("|");
  return { type: value.slice(0, index), key: value.slice(index + 1) };
}

export function printTargetLabel(targets, type, key) {
  const target = targets.find((item) => item.type === type && item.key === key);
  return target ? target.name : type + "/" + key;
}

export function fillPrintTargetOptions(targets, select, includeAll) {
  const groups = [
    { label: "单据", type: "DOC" },
    { label: "报表", type: "REPORT" },
  ];
  select.innerHTML =
    (includeAll ? '<option value="">全部目标</option>' : "") +
    groups
      .map((group) => {
        const options = targets
          .filter((target) => target.type === group.type)
          .map(
            (target) =>
              `<option value="${target.type}|${target.key}">${escapeHtml(target.name)}</option>`
          )
          .join("");
        return options ? `<optgroup label="${group.label}">${options}</optgroup>` : "";
      })
      .join("");
}

export function builtinPrintColumns(targets, type, key) {
  const target = targets.find((item) => item.type === type && item.key === key);
  if (!target) return [];
  return target.builtin.columns.map((column) => ({
    column_key: column.column_key,
    visible: column.visible,
    width_mm: column.width_mm,
    align: column.align,
    font_size_pt: column.font_size_pt,
    bold: column.bold,
  }));
}

// 针式预设只改前端选择项，落库仍是 CUSTOM + 宽高，不需要改纸张枚举与表结构。
export function printPaperPresetKey(template) {
  if (template && template.page_size === "CUSTOM") {
    for (const [key, size] of Object.entries(PRINT_PAPER_PRESETS)) {
      if (
        Number(template.paper_width_mm) === size.width &&
        Number(template.paper_height_mm) === size.height
      ) {
        return key;
      }
    }
  }
  return template ? template.page_size : "A4";
}

export function printPageDimensions(ctx) {
  const preset = PRINT_PAPER_PRESETS[ctx.pageSizeSelect.value];
  let width = 210;
  let height = 297;
  if (preset) {
    width = preset.width;
    height = preset.height;
  } else if (ctx.pageSizeSelect.value === "A5") {
    width = 148;
    height = 210;
  } else if (ctx.pageSizeSelect.value === "CUSTOM") {
    width = Number(ctx.paperWidthInput.value || 0) || 210;
    height = Number(ctx.paperHeightInput.value || 0) || 297;
  }
  if (ctx.orientationSelect.value === "LANDSCAPE") [width, height] = [height, width];
  return { width, height };
}
