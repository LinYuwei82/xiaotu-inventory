/* app/finance_view.js：收付款页骨架、核销分摊与记录表渲染。 */
import { escapeHtml, money } from "./core_format.js";

export function financePageHtml(today) {
  return `
    <div class="page-head">
      <div>
        <h2>收付款</h2>
        <p class="page-sub">可全额核销、部分核销或作为预收/预付；撤销通过负数记录回冲，不删除历史</p>
        <p class="page-sub">统计范围：仅统计 v7 迁移之后审核的单据，升级前已审核单据不计入往来与账龄</p>
      </div>
      <div class="toolbar">
        <select data-role="direction">
          <option value="1">收款</option>
          <option value="-1">付款</option>
        </select>
        <button class="btn" data-role="refresh">刷新</button>
      </div>
    </div>
    <div class="card">
      <h3>新建收付款单</h3>
      <div class="grid-form">
        <label class="field"><span>往来单位</span><select data-role="partner"></select></label>
        <label class="field"><span>资金账户</span><select data-role="account"></select></label>
        <label class="field"><span>结算方式</span>
          <select data-role="method">
            <option value="CASH">现金</option>
            <option value="BANK">银行</option>
            <option value="WECHAT">微信</option>
            <option value="ALIPAY">支付宝</option>
            <option value="OTHER">其他</option>
          </select>
        </label>
        <label class="field"><span>金额（元）</span><input type="text" inputmode="decimal" data-role="amount" value="0.00" /></label>
        <label class="field"><span>日期</span><input type="date" data-role="date" value="${today}" /></label>
        <label class="field"><span>经办人</span><input type="text" data-role="operator" placeholder="默认当前用户" /></label>
        <label class="field"><span>备注</span><input type="text" data-role="note" /></label>
      </div>
      <p class="page-sub">分摊明细可留空（预收/预付）或只勾选部分单据；分摊合计不能超过单据金额</p>
      <table class="table" data-role="allocations"></table>
      <div class="toolbar">
        <button class="btn" data-role="submit">保存收付款单</button>
      </div>
    </div>
    <div class="card">
      <h3>未核销单据</h3>
      <table class="table" data-role="rows"></table>
    </div>
    <div class="card">
      <h3>收付款记录</h3>
      <table class="table" data-role="settlements"></table>
    </div>`;
}

export function allocationRowsHtml(allocations) {
  if (!allocations.length) {
    return '<tbody><tr><td class="empty">该往来单位暂无未核销单据，可直接保存为预收/预付</td></tr></tbody>';
  }
  return `<thead><tr><th>选择</th><th>单号</th><th>日期</th>
      <th>未核销（元）</th><th>本次分摊（元）</th></tr></thead>
    <tbody>${allocations
      .map(
        (row, index) => `<tr>
          <td><input type="checkbox" data-alloc="${index}" ${row.selected ? "checked" : ""} /></td>
          <td>${escapeHtml(row.doc_no)}</td>
          <td>${escapeHtml(row.biz_date)}</td>
          <td>${money(row.outstanding_cents)}</td>
          <td><input type="text" inputmode="decimal" data-alloc-amount="${index}"
            value="${row.amount}" ${row.selected ? "" : "disabled"} /></td>
        </tr>`
      )
      .join("")}</tbody>`;
}

export function outstandingRowsHtml(rows) {
  if (!rows.length) return '<tbody><tr><td class="empty">暂无未核销单据</td></tr></tbody>';
  return `<thead><tr><th>单号</th><th>类型</th><th>往来单位</th><th>日期</th>
       <th>金额（元）</th><th>已核销</th><th>未核销</th><th>状态</th><th></th></tr></thead>
     <tbody>${rows
       .map(
         (row) => `<tr>
           <td>${escapeHtml(row.doc_no)}</td>
           <td>${escapeHtml(row.doc_type)}</td>
           <td>${escapeHtml(row.partner_name || "未指定")}</td>
           <td>${escapeHtml(row.biz_date)}</td>
           <td>${money(row.amount_cents)}</td>
           <td>${money(row.settled_cents)}</td>
           <td>${money(row.outstanding_cents)}</td>
           <td>${escapeHtml(row.status)}</td>
           <td>${row.outstanding_cents !== 0 ? `<button class="btn small" data-settle="${row.id}">核销</button>` : ""}</td>
         </tr>`
       )
       .join("")}</tbody>`;
}

export function settlementRowsHtml(rows, accountName, methodText) {
  if (!rows.length) return '<tbody><tr><td class="empty">暂无收付款记录</td></tr></tbody>';
  return `<thead><tr><th>单号</th><th>类型</th><th>往来单位</th><th>账户</th>
       <th>方式</th><th>经办人</th><th>日期</th><th>金额（元）</th><th>备注</th><th></th></tr></thead>
     <tbody>${rows
       .map(
         (row, index) => `<tr>
           <td>${escapeHtml(row.settle_no)}</td>
           <td>${row.direction === 1 ? "收款" : "付款"}</td>
           <td>${escapeHtml(row.partner_name || "未指定")}</td>
           <td>${escapeHtml(accountName(row.account_id))}</td>
           <td>${escapeHtml(methodText(row.method))}</td>
           <td>${escapeHtml(row.operator || "")}</td>
           <td>${escapeHtml(row.settled_on)}</td>
           <td>${money(row.amount_cents)}</td>
           <td>${escapeHtml(row.note)}</td>
           <td>${row.reverses_id === 0 && row.amount_cents > 0 ? `<button class="btn small" data-reverse="${index}">撤销</button>` : ""}</td>
         </tr>`
       )
       .join("")}</tbody>`;
}
