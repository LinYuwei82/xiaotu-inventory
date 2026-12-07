/* app/order_actions.js：订单列表的操作按钮（打印、导出、确认、编辑、删除、下推、关闭）。
 * 由 order.js 拆出；页面状态与 DOM 引用统一通过 ctx 传入。
 */
import { api } from "./core_api.js";
import { askConfirm } from "./core_dialog.js";
import { showNotice } from "./core_state.js";
import { openOrderConvert } from "./order_convert.js";
import { editOrder } from "./order_save.js";
import { exportPdfTarget, printTarget } from "./print.js";

function printPath(ctx, id) {
  return "/api/print/render?target_type=DOC&target_key=" + ctx.docType + "&doc_id=" + id;
}

async function printOrder(ctx, id) {
  await printTarget(printPath(ctx, id));
  return false;
}

async function exportOrderPdf(ctx, id) {
  const doc = ctx.documentList.rowById(id);
  await exportPdfTarget(printPath(ctx, id), doc ? doc.doc_no : undefined);
  return false;
}

async function approveOrder(ctx, id) {
  if (!(await askConfirm(`确认订单后不可再改单，只能${ctx.config.convertTitle}或关闭。继续？`))) {
    return false;
  }
  const doc = ctx.documentList.rowById(id);
  await api("POST", "/api/documents/" + id + "/approve", doc ? { version: doc.version } : {});
  showNotice("订单已确认", "ok");
  return true;
}

async function deleteOrder(ctx, id) {
  if (!(await askConfirm("确认删除这张订单草稿？"))) return false;
  const doc = ctx.documentList.rowById(id);
  await api("DELETE", "/api/documents/" + id + (doc ? "?version=" + doc.version : ""));
  if (ctx.editingId === id) ctx.resetForm();
  showNotice("订单草稿已删除", "ok");
  return true;
}

async function closeOrder(ctx, id) {
  if (!(await askConfirm(`关闭后订单不能再${ctx.config.convertTitle}，确认？`))) return false;
  await api("POST", "/api/documents/" + id + "/close");
  showNotice("订单已关闭", "ok");
  return true;
}

const ORDER_ACTIONS = {
  print: printOrder,
  pdf: exportOrderPdf,
  approve: approveOrder,
  edit: (ctx, id) => editOrder(ctx, ctx.documentList.rowById(id)).then(() => false),
  delete: deleteOrder,
  convert: (ctx, id) => openOrderConvert(ctx, ctx.documentList.rowById(id)).then(() => false),
  close: closeOrder,
};

async function runOrderAction(ctx, button, id) {
  const action = ORDER_ACTIONS[button.dataset.role];
  const shouldReload = action ? await action(ctx, id) : true;
  if (shouldReload) await ctx.reload();
}

export function bindOrderListActions(ctx) {
  ctx.documentList.table.addEventListener("click", async (event) => {
    const button = event.target.closest("button");
    if (!button) return;
    const id = Number(event.target.closest("tr").dataset.id);
    try {
      await runOrderAction(ctx, button, id);
    } catch (error) {
      showNotice(error.message, "error");
    }
  });
}
