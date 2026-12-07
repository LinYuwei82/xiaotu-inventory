/* app/document_actions.js：单据列表的操作按钮（打印、导出、审核、反审核、删除、编辑）。
 * 由 document.js 拆出；页面状态与 DOM 引用统一通过 ctx 传入。
 */
import { api } from "./core_api.js";
import { askConfirm } from "./core_dialog.js";
import { downloadCsv, downloadXlsx } from "./core_export.js";
import { showNotice } from "./core_state.js";
import { editDocument } from "./document_save.js";
import { exportPdfTarget, printTarget } from "./print.js";

function printPath(ctx, id) {
  return "/api/print/render?target_type=DOC&target_key=" + ctx.docType + "&doc_id=" + id;
}

async function printDocument(ctx, id) {
  await printTarget(printPath(ctx, id));
  return false;
}

async function exportDocumentPdf(ctx, id) {
  const doc = ctx.documentList.rowById(id);
  await exportPdfTarget(printPath(ctx, id), doc ? doc.doc_no : undefined);
  return false;
}

async function exportDocumentFile(id, format) {
  if (format === "csv") await downloadCsv("/api/documents/" + id + "/export?format=csv");
  else await downloadXlsx("/api/documents/" + id + "/export?format=xlsx");
  showNotice(format === "csv" ? "已导出 CSV" : "已导出 Excel", "ok");
  return false;
}

async function reverseDocument(ctx, id) {
  if (!(await askConfirm("反审核会生成反向库存流水，确认继续？"))) return false;
  const doc = ctx.documentList.rowById(id);
  await api("POST", "/api/documents/" + id + "/reverse", doc ? { version: doc.version } : {});
  showNotice("已反审核", "ok");
  return true;
}

async function approveDocument(ctx, id) {
  if (!(await askConfirm("审核后才会写库存流水，确认继续？"))) return false;
  const doc = ctx.documentList.rowById(id);
  await api("POST", "/api/documents/" + id + "/approve", doc ? { version: doc.version } : {});
  showNotice("已审核", "ok");
  return true;
}

async function deleteDocument(ctx, id) {
  if (!(await askConfirm("确认删除这张草稿？"))) return false;
  const doc = ctx.documentList.rowById(id);
  await api("DELETE", "/api/documents/" + id + (doc ? "?version=" + doc.version : ""));
  if (ctx.editingId === id) ctx.resetForm();
  showNotice("草稿已删除", "ok");
  return true;
}

const DOCUMENT_ACTIONS = {
  print: printDocument,
  pdf: exportDocumentPdf,
  "export-csv": (ctx, id) => exportDocumentFile(id, "csv"),
  "export-xlsx": (ctx, id) => exportDocumentFile(id, "xlsx"),
  reverse: reverseDocument,
  approve: approveDocument,
  delete: deleteDocument,
  edit: (ctx, id) => editDocument(ctx, ctx.documentList.rowById(id)).then(() => false),
};

async function runDocumentAction(ctx, button, id) {
  const action = DOCUMENT_ACTIONS[button.dataset.role];
  const shouldReload = action ? await action(ctx, id) : true;
  if (shouldReload) await ctx.reload();
}

export function bindDocumentListActions(ctx) {
  ctx.documentList.table.addEventListener("click", async (event) => {
    const button = event.target.closest("button");
    if (!button) return;
    const id = Number(event.target.closest("tr").dataset.id);
    try {
      await runDocumentAction(ctx, button, id);
    } catch (error) {
      showNotice(error.message, "error");
    }
  });
}
