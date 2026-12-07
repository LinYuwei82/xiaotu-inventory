/* app/print_template.js：打印模板配置页的 DOM 上下文与加载编排。 */
import { api } from "./core_api.js";
import { printTemplatePageHtml } from "./print_template_view.js";
import { fillPrintTargetOptions } from "./print_template_model.js";
import {
  bindPrintTemplateEvents,
  reloadPrintTemplates,
} from "./print_template_events.js";

function printTemplateContext(mount) {
  const role = (name) => mount.querySelector(`[data-role="${name}"]`);
  return {
    mount,
    filterSelect: role("filter-target"),
    editorCard: role("editor-card"),
    editorTitle: role("editor-title"),
    editorTarget: role("target"),
    nameInput: role("name"),
    codeInput: role("code"),
    pageSizeSelect: role("page-size"),
    orientationSelect: role("orientation"),
    paperKindSelect: role("paper-kind"),
    scaleModeSelect: role("scale-mode"),
    layoutHint: role("layout-hint"),
    marginInput: role("margin"),
    fontInput: role("font-size"),
    paperWidthInput: role("paper-width"),
    paperHeightInput: role("paper-height"),
    headerInput: role("header"),
    footerInput: role("footer"),
    showPageNoInput: role("show-page-no"),
    isDefaultInput: role("is-default"),
    activeInput: role("active"),
    customSizeFields: mount.querySelectorAll('[data-role="custom-size"]'),
    columnsTable: role("columns"),
    listTable: role("list"),
    targets: [],
    templates: [],
    editing: null,
    editingColumns: [],
  };
}

export async function printTemplatePage(mount) {
  mount.innerHTML = printTemplatePageHtml();
  const ctx = printTemplateContext(mount);
  bindPrintTemplateEvents(ctx);

  ctx.targets = await api("GET", "/api/print/targets");
  fillPrintTargetOptions(ctx.targets, ctx.filterSelect, true);
  fillPrintTargetOptions(ctx.targets, ctx.editorTarget, false);
  await reloadPrintTemplates(ctx);
}
