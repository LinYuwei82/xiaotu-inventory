/* app/document_setup.js：单据录入页的选项加载与表单重置。
 * 由 document.js 拆出；页面状态与 DOM 引用统一通过 ctx 传入。
 */
import { api, newRequestId } from "./core_api.js";
import { clearDraft } from "./core_draft.js";
import {
  partnerOptionsHtml,
  salespersonOptionsHtml,
  warehouseSelectOptionsHtml,
} from "./select_options.js";

export function createDocumentContext(mount, config, flags, documentList) {
  // ctx 汇集页面可变状态与 DOM 引用，供 document_* 各模块共用，避免层层传参。
  return {
    config,
    docType: config.docType,
    costAdjust: flags.costAdjust,
    otherDoc: flags.otherDoc,
    salesDoc: flags.salesDoc,
    flags,
    mount,
    form: mount.querySelector('[data-role="form"]'),
    warehouseSelect: mount.querySelector('[data-role="warehouse"]'),
    targetWarehouseSelect: mount.querySelector('[data-role="target-warehouse"]'),
    dateInput: mount.querySelector('[data-role="date"]'),
    linesTable: mount.querySelector('[data-role="lines"]'),
    partnerSelect: mount.querySelector('[data-role="partner-select"]'),
    bizCategorySelect: mount.querySelector('[data-role="biz-category"]'),
    salespersonSelect: mount.querySelector('[data-role="salesperson"]'),
    remarkInput: mount.querySelector('[data-role="remark"]'),
    documentList,
    warehouses: [],
    items: [],
    editingId: 0,
    // 乐观锁版本与幂等键：版本随详情/列表带回，request_id 每次新建页生成一次。
    editingVersion: -1,
    requestId: newRequestId(),
    // 录入页的脏标记：任一字段变动即置脏，保存成功、重置或切换单据后清除。
    dirty: false,
    // 长表单本地草稿的进入时间：只恢复「进入后确实改过」的草稿。
    draftEnteredAt: Date.now(),
  };
}

export async function reloadDocumentData(ctx) {
  const [warehouseList, itemList, partnerList, employeeList] = await Promise.all([
    api("GET", "/api/warehouses"),
    api("GET", "/api/items"),
    ctx.config.partnerApi ? api("GET", ctx.config.partnerApi) : Promise.resolve([]),
    ctx.salesDoc ? api("GET", "/api/employees") : Promise.resolve([]),
  ]);
  ctx.warehouses = warehouseList;
  ctx.items = itemList;
  if (ctx.config.partnerApi) {
    ctx.partnerSelect.innerHTML = partnerOptionsHtml(partnerList);
  }
  if (ctx.salesDoc) {
    // 停用/离职职员仍列在历史单据里，这里保留可选项并标注，不隐藏。
    ctx.salespersonSelect.innerHTML = salespersonOptionsHtml(employeeList);
  }
  const options = warehouseSelectOptionsHtml(ctx.warehouses);
  ctx.warehouseSelect.innerHTML = options;
  if (ctx.config.twoWarehouse) {
    ctx.targetWarehouseSelect.innerHTML = options;
    if (ctx.warehouses.filter((warehouse) => warehouse.status).length > 1) {
      ctx.targetWarehouseSelect.selectedIndex = 1;
    }
  }
  await ctx.documentList.reload();
  const tbody = ctx.linesTable.querySelector("tbody");
  if (!tbody || !tbody.children.length) {
    ctx.resetLines();
  }
}

export function resetDocumentForm(ctx) {
  ctx.editingId = 0;
  ctx.editingVersion = -1;
  // 提交成功/取消后作废幂等键，下一次新建重新生成。
  ctx.requestId = newRequestId();
  ctx.dirty = false;
  // 提交成功、取消编辑都算显式结束，本地草稿一并清掉。
  clearDraft(ctx.docType);
  ctx.mount.querySelector('[data-role="cancel-edit"]').hidden = true;
  ctx.form.querySelector('[data-role="partner"]').value = "";
  if (ctx.partnerSelect) ctx.partnerSelect.value = "";
  if (ctx.otherDoc) ctx.bizCategorySelect.value = "OTHER";
  if (ctx.salesDoc) ctx.salespersonSelect.value = "0";
  ctx.remarkInput.value = "";
  ctx.dateInput.value = new Date().toISOString().slice(0, 10);
  ctx.resetLines();
}
