/* app/order.js：开单页（销售订单 / 采购订单）的配置、装配、加载与事件绑定。
 * 由原 web/app.js 按职责拆出；选项加载/表单重置见 order_setup，
 * 明细行、草稿、保存、下推与列表操作分别见 order_lines / order_draft /
 * order_save / order_convert / order_actions。
 */
import { startDraftTimer } from "./core_draft.js";import { createDocumentList } from "./documents.js";
import { orderListColumns, orderPageHtml } from "./order_view.js";
import { addOrderLine, resetOrderLines } from "./order_lines.js";
import { restoreOrderDraftIfAny, saveOrderDraftNow } from "./order_draft.js";
import { saveOrder } from "./order_save.js";
import { submitOrderConvert } from "./order_convert.js";
import { bindOrderListActions } from "./order_actions.js";
import { createOrderContext, orderPageConfig, reloadOrderData, resetOrderForm } from "./order_setup.js";

export async function orderPage(mount, options = {}) {
  const config = orderPageConfig(options);
  const docType = config.docType;

  mount.innerHTML = orderPageHtml(config);

  const documentList = createDocumentList({
    docType,
    mount: mount.querySelector('[data-role="doc-list"]'),
    emptyText: config.emptyLabel,
    columns: orderListColumns(config, docType),
  });

  const ctx = createOrderContext(mount, config, documentList);
  ctx.addLine = (line) => addOrderLine(ctx, line);
  ctx.resetLines = () => resetOrderLines(ctx);
  ctx.reload = () => reloadOrderData(ctx);
  ctx.resetForm = () => resetOrderForm(ctx);
  ctx.saveDraftNow = () => saveOrderDraftNow(ctx);

  const { form, dateInput, convertDate, convertCard } = ctx;
  dateInput.value = new Date().toISOString().slice(0, 10);
  convertDate.value = dateInput.value;

  mount.querySelector('[data-role="add-line"]').addEventListener("click", () => ctx.addLine());
  mount.querySelector('[data-role="refresh"]').addEventListener("click", () => ctx.reload());
  // 订单表单只有改过才写本地草稿。
  form.addEventListener("input", () => {
    ctx.formDirty = true;
  });
  form.addEventListener("change", () => {
    ctx.formDirty = true;
  });
  mount.querySelector('[data-role="cancel-edit"]').addEventListener("click", () => ctx.resetForm());
  mount.querySelector('[data-role="save-draft"]').addEventListener("click", () => saveOrder(ctx, true));
  mount.querySelector('[data-role="submit"]').addEventListener("click", () => saveOrder(ctx, false));
  mount.querySelector('[data-role="convert-submit"]').addEventListener("click", () => submitOrderConvert(ctx));
  mount.querySelector('[data-role="convert-cancel"]').addEventListener("click", () => {
    convertCard.hidden = true;
    ctx.convertingId = 0;
  });

  bindOrderListActions(ctx);

  await ctx.reload();
  startDraftTimer(ctx.saveDraftNow);
  await restoreOrderDraftIfAny(ctx);
}
