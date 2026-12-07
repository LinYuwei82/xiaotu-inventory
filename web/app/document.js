/* app/document.js：业务单据列表与单据详情编辑页的装配、加载与事件绑定。
 * 由原 web/app.js 按职责拆出；选项加载/表单重置见 document_setup，
 * 明细行、草稿、保存与列表操作分别见 document_lines / document_draft /
 * document_save / document_actions。
 */
import { can } from "./core_state.js";
import { startDraftTimer } from "./core_draft.js";
import { setUnsavedGuard } from "./core.js";
import { documentListColumns, documentPageHtml } from "./document_view.js";
import { createDocumentList } from "./documents.js";
import { addDocumentLine, recalcDocumentTotals, resetDocumentLines } from "./document_lines.js";
import { restoreDocumentDraftIfAny, saveDocumentDraftNow } from "./document_draft.js";
import { saveDocument } from "./document_save.js";
import { bindDocumentListActions } from "./document_actions.js";
import { createDocumentContext, reloadDocumentData, resetDocumentForm } from "./document_setup.js";

export async function documentPage(mount, config) {
  const docType = config.docType;
  const costAdjust = !!config.costAdjust;
  // 只有其他出入库有业务类型；入库可用期初，出库可用领用与报损，赠品两方向通用。
  const otherDoc = docType === "OTH_IN" || docType === "OTH_OUT";
  const salesDoc = docType === "SAL_OUT" || docType === "SAL_RET";
  const flags = { costAdjust, otherDoc, salesDoc };

  mount.innerHTML = documentPageHtml(config, flags);

  const form = mount.querySelector('[data-role="form"]');
  const dateInput = mount.querySelector('[data-role="date"]');
  const documentList = createDocumentList({
    docType,
    mount: mount.querySelector('[data-role="doc-list"]'),
    emptyText: `还没有${config.docLabel}单`,
    columns: documentListColumns(config, flags),
  });

  const ctx = createDocumentContext(mount, config, flags, documentList);
  ctx.addLine = (line) => addDocumentLine(ctx, line);
  ctx.recalcTotals = () => recalcDocumentTotals(ctx);
  ctx.resetLines = () => resetDocumentLines(ctx);
  ctx.reload = () => reloadDocumentData(ctx);
  ctx.resetForm = () => resetDocumentForm(ctx);
  ctx.saveDraftNow = () => saveDocumentDraftNow(ctx);

  dateInput.value = new Date().toISOString().slice(0, 10);
  if (costAdjust && !can("cost.adjust")) {
    mount.querySelector('[data-role="submit"]').hidden = true;
  }

  // 只有真正录过内容才拦：任一输入/选择变动即置脏，离开前确认一次。
  form.addEventListener("input", () => {
    ctx.dirty = true;
  });
  form.addEventListener("change", () => {
    ctx.dirty = true;
  });
  setUnsavedGuard(() => ctx.dirty);

  mount.querySelector('[data-role="add-line"]').addEventListener("click", () => ctx.addLine());
  mount.querySelector('[data-role="refresh"]').addEventListener("click", () => ctx.reload());
  mount.querySelector('[data-role="cancel-edit"]').addEventListener("click", () => ctx.resetForm());
  mount.querySelector('[data-role="save-draft"]').addEventListener("click", () => saveDocument(ctx, true));
  mount.querySelector('[data-role="submit"]').addEventListener("click", () => saveDocument(ctx, false));

  bindDocumentListActions(ctx);

  await ctx.reload();
  startDraftTimer(ctx.saveDraftNow);
  await restoreDocumentDraftIfAny(ctx);
}
