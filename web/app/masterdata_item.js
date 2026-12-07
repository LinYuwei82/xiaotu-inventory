/* app/masterdata_item.js：商品页在通用 CRUD 之上的分类/条码列与筛选配置。
 * 由 masterdata.js 拆出；税率按百分数录入，提交时换回整数万分比。
 */
import { crudPage } from "./masterdata.js";
import {
  barcodeProblem,
  bindBarcodeEditor,
  readBarcodes,
  saveItemBarcodes,
} from "./masterdata_barcode.js";

const ITEM_COLUMNS = [
  { key: "code", label: "编码", type: "string" },
  { key: "name", label: "名称", type: "string" },
  { key: "spec", label: "规格", type: "string" },
  { key: "category_name", label: "分类", type: "string" },
  { key: "barcode", label: "主条码", type: "string" },
  { key: "unit", label: "单位", type: "string" },
  { key: "tax_rate_bp", label: "税率", type: "percent_bp" },
  { key: "status", label: "启用", type: "bool" },
];

const ITEM_FILTERS = [
  {
    key: "category_id",
    label: "分类",
    optionsApi: "/api/item-categories",
    allLabel: "全部分类",
    zeroLabel: "未分类",
  },
  { key: "q", label: "搜索", placeholder: "编码 / 名称 / 条码" },
];

function itemFields(def) {
  return def.fields
    .filter((field) => field.key !== "barcode")
    .map((field) =>
      field.key === "tax_rate_bp" ? { ...field, label: "税率（%）", scale: 100 } : field
    );
}

const BARCODE_FIELD_HTML = `<div class="field" data-role="barcode-editor">
    <span>条码（主码 + 备用码）</span>
    <div data-role="barcode-rows"></div>
    <button class="btn" type="button" data-role="add-barcode">添加条码</button>
    <span class="page-sub">选中「主码」的那一行会同步到商品条码字段；扫码可命中任意一个码。</span>
  </div>`;

// 条码支持一商品多码：表单里逐行维护，主码排第一并同步到 item.barcode。
export function itemPage(mount, def) {
  let pendingBarcodes = [];
  return crudPage(mount, {
    ...def,
    columns: ITEM_COLUMNS,
    fields: itemFields(def),
    formExtra: () => BARCODE_FIELD_HTML,
    bindFormExtra: (form, row) => bindBarcodeEditor(form, row),
    beforeSave(payload) {
      const codes = readBarcodes(mount.querySelector('[data-role="form"]'));
      const problem = barcodeProblem(codes);
      if (problem) return problem;
      pendingBarcodes = codes;
      payload.barcode = codes[0] || "";
      return "";
    },
    afterSave: (saved) => saveItemBarcodes(saved, pendingBarcodes),
    filters: ITEM_FILTERS,
  });
}
