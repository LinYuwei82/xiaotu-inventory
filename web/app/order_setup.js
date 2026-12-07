/* app/order_setup.js：开单页的选项加载与表单重置。
 * 由 order.js 拆出；页面状态与 DOM 引用统一通过 ctx 传入。
 */
import { api, newRequestId } from "./core_api.js";
import { clearDraft } from "./core_draft.js";
import {
  partnerOptionsHtml,
  salespersonOptionsHtml,
  warehouseSelectOptionsHtml,
} from "./select_options.js";

export function orderPageConfig(options) {
  return {
    docType: "SAL_ORDER",
    title: "销售订单",
    subtitle: "只做需求确认与转出库来源，不占库存、不写流水、不产生往来",
    partnerLabel: "客户",
    partnerApi: "/api/customers",
    warehouseLabel: "预计出库仓",
    convertTitle: "转出库",
    convertWarehouseLabel: "出库仓库",
    convertDateLabel: "出库日期",
    convertAction: "转出库",
    convertSubmit: "确认转出",
    convertNotice: "已生成销售出库单：",
    convertedLabel: "已转出库",
    partialLabel: "部分转出",
    emptyLabel: "还没有销售订单",
    ...options,
  };
}

export function createOrderContext(mount, config, documentList) {
  // ctx 汇集页面可变状态与 DOM 引用，供 order_* 各模块共用。
  return {
    config,
    docType: config.docType,
    mount,
    form: mount.querySelector('[data-role="form"]'),
    warehouseSelect: mount.querySelector('[data-role="warehouse"]'),
    dateInput: mount.querySelector('[data-role="date"]'),
    customerSelect: mount.querySelector('[data-role="customer"]'),
    salespersonSelect: mount.querySelector('[data-role="salesperson"]'),
    remarkInput: mount.querySelector('[data-role="remark"]'),
    linesTable: mount.querySelector('[data-role="lines"]'),
    convertCard: mount.querySelector('[data-role="convert-card"]'),
    convertTitle: mount.querySelector('[data-role="convert-title"]'),
    convertWarehouse: mount.querySelector('[data-role="convert-warehouse"]'),
    convertDate: mount.querySelector('[data-role="convert-date"]'),
    convertLines: mount.querySelector('[data-role="convert-lines"]'),
    documentList,
    warehouses: [],
    items: [],
    customers: [],
    editingId: 0,
    editingVersion: -1,
    requestId: newRequestId(),
    convertingId: 0,
    convertRequestId: "",
    // 订单录入的本地草稿：只有改过表单才写，按订单类型分键。
    formDirty: false,
    draftEnteredAt: Date.now(),
  };
}

export async function reloadOrderData(ctx) {
  const [warehouseList, itemList, customerList, employeeList] = await Promise.all([
    api("GET", "/api/warehouses"),
    api("GET", "/api/items"),
    api("GET", ctx.config.partnerApi),
    ctx.docType === "SAL_ORDER" ? api("GET", "/api/employees") : Promise.resolve([]),
  ]);
  ctx.warehouses = warehouseList;
  ctx.items = itemList;
  ctx.customers = customerList;
  const warehouseOptions = warehouseSelectOptionsHtml(ctx.warehouses);
  ctx.warehouseSelect.innerHTML = warehouseOptions;
  ctx.convertWarehouse.innerHTML = warehouseOptions;
  ctx.customerSelect.innerHTML = partnerOptionsHtml(ctx.customers);
  if (ctx.salespersonSelect) {
    ctx.salespersonSelect.innerHTML = salespersonOptionsHtml(employeeList);
  }
  await ctx.documentList.reload();
  const tbody = ctx.linesTable.querySelector("tbody");
  if (!tbody || !tbody.children.length) {
    ctx.resetLines();
  }
}

export function resetOrderForm(ctx) {
  ctx.editingId = 0;
  ctx.editingVersion = -1;
  ctx.requestId = newRequestId();
  ctx.formDirty = false;
  // 确认保存成功、取消编辑都清掉本地草稿。
  clearDraft(ctx.docType);
  ctx.mount.querySelector('[data-role="cancel-edit"]').hidden = true;
  ctx.customerSelect.value = "";
  if (ctx.salespersonSelect) ctx.salespersonSelect.value = "0";
  ctx.remarkInput.value = "";
  ctx.dateInput.value = new Date().toISOString().slice(0, 10);
  ctx.resetLines();
}
