/* app/stock_view.js：库存页骨架、余额与流水表格。 */
import { bizTypeText, escapeHtml, money, qtyIsNegative, qtyText } from "./core_format.js";

export function stockPageHtml() {
  return `
    <div class="page-head">
      <div>
        <h2>库存</h2>
        <p class="page-sub">余额由库存流水派生；流水只增不改</p>
      </div>
      <button class="btn" data-role="refresh">刷新</button>
    </div>
    <div class="card">
      <h3>库存余额</h3>
      <table class="table" data-role="balances"></table>
    </div>
    <div class="card">
      <div class="card-head">
        <h3>库存流水</h3>
        <select data-role="flow">
          <option value="">全部方向</option>
          <option value="in">仅入库</option>
          <option value="out">仅出库</option>
        </select>
      </div>
      <table class="table" data-role="ledger"></table>
    </div>
    <div class="card">
      <div class="card-head">
        <h3>成本重算核对</h3>
        <button class="btn small" data-role="recalc">开始核对</button>
      </div>
      <p class="page-sub">按库存流水重放移动加权平均，与当前账面结存比对；只读，不修改任何数据</p>
      <p class="page-sub" data-role="recalc-summary"></p>
      <table class="table" data-role="recalc"></table>
    </div>`;
}

export function stockBalancesHtml(balances) {
  if (!balances.length) return '<tbody><tr><td class="empty">暂无库存</td></tr></tbody>';
  return `<thead><tr><th>商品编码</th><th>商品名称</th><th>仓库</th><th>数量</th><th>金额（元）</th></tr></thead>
     <tbody>${balances
       .map(
         (row) => `<tr>
           <td>${escapeHtml(row.item_code)}</td>
           <td>${escapeHtml(row.item_name)}</td>
           <td>${escapeHtml(row.warehouse_name)}</td>
           <td class="${qtyIsNegative(row.qty) ? "negative" : ""}">${qtyText(row.qty)}</td>
           <td>${money(row.amount_cents)}</td>
         </tr>`
       )
       .join("")}</tbody>`;
}

export function filterStockLedger(ledger, direction) {
  return ledger.filter((row) => {
    if (!direction) return true;
    return direction === "in" ? Number(row.qty) > 0 : Number(row.qty) < 0;
  });
}

export function stockLedgerHtml(ledger) {
  if (!ledger.length) return '<tbody><tr><td class="empty">暂无流水</td></tr></tbody>';
  return `<thead><tr><th>时间</th><th>类型</th><th>单据号</th><th>商品</th><th>仓库</th><th>数量</th><th>金额（元）</th></tr></thead>
     <tbody>${ledger
       .map(
         (row) => `<tr>
           <td>${escapeHtml(row.biz_time)}</td>
           <td>${escapeHtml(row.biz_type_label || bizTypeText(row.biz_type))}</td>
           <td>${escapeHtml(row.doc_no)}</td>
           <td>${escapeHtml(row.item_code + " " + row.item_name)}</td>
           <td>${escapeHtml(row.warehouse_name)}</td>
           <td class="${qtyIsNegative(row.qty) ? "negative" : ""}">${qtyText(row.qty)}</td>
           <td>${money(row.amount_cents)}</td>
         </tr>`
       )
       .join("")}</tbody>`;
}
