/* app/masterdata_barcode.js：商品多条码编辑、主码排序与保存。 */
import { escapeHtml } from "./core_format.js";
import { api } from "./core_api.js";

function barcodeRowHtml(code, primary) {
  return `<div class="barcode-row" data-role="barcode-row">
      <input type="text" data-code value="${escapeHtml(code || "")}" placeholder="条码" />
      <label class="inline-check"><input type="radio" name="item-primary-barcode" data-primary ${primary ? "checked" : ""} /> 主码</label>
      <button class="link danger" type="button" data-role="remove-barcode">删除</button>
    </div>`;
}

export function readBarcodes(form) {
  const rows = Array.from(form.querySelectorAll('[data-role="barcode-row"]'));
  const codes = [];
  let primary = -1;
  for (const row of rows) {
    const value = row.querySelector("[data-code]").value.trim();
    if (!value) continue;
    if (row.querySelector("[data-primary]").checked && primary < 0) primary = codes.length;
    codes.push(value);
  }
  if (primary > 0) codes.unshift(codes.splice(primary, 1)[0]);
  return codes;
}

export function bindBarcodeEditor(form, row) {
  const rows = form.querySelector('[data-role="barcode-rows"]');
  const codes = row && Array.isArray(row.barcodes) && row.barcodes.length
    ? row.barcodes
    : [row && row.barcode ? row.barcode : ""];
  rows.innerHTML = codes.map((code, index) => barcodeRowHtml(code, index === 0)).join("");
  form.querySelector('[data-role="add-barcode"]').addEventListener("click", () => {
    rows.insertAdjacentHTML("beforeend", barcodeRowHtml("", false));
  });
  rows.addEventListener("click", (event) => {
    const button = event.target.closest('[data-role="remove-barcode"]');
    if (!button) return;
    const rowElement = button.closest('[data-role="barcode-row"]');
    if (rows.querySelectorAll('[data-role="barcode-row"]').length <= 1) {
      rowElement.querySelector("[data-code]").value = "";
      return;
    }
    rowElement.remove();
  });
}

export function barcodeProblem(codes) {
  const seen = new Set();
  for (const code of codes) {
    if (seen.has(code)) return "条码重复：" + code;
    seen.add(code);
  }
  return "";
}

export async function saveItemBarcodes(saved, barcodes) {
  if (!saved || !saved.id) return;
  await api("PUT", "/api/items/" + saved.id + "/barcodes", { barcodes });
}
