/* app/salesreport_statement_view.js：对账单页骨架与结果表格。 */
import { escapeHtml, money } from "./core_format.js";

export function statementPageHtml(today) {
  return `
    <div class="page-head">
      <div>
        <h2>对账单</h2>
        <p class="page-sub">期初 + 期间单据 − 期间核销 = 期末；只读，金额单位为元</p>
        <p class="page-sub">统计范围：仅统计 v7 迁移之后审核的单据，升级前已审核单据不计入</p>
      </div>
      <div class="toolbar">
        <select data-role="direction">
          <option value="1">应收对账单</option>
          <option value="-1">应付对账单</option>
        </select>
        <select data-role="partner"></select>
        <input type="date" data-role="from" value="${today.slice(0, 8)}01" />
        <input type="date" data-role="to" value="${today}" />
        <button class="btn" data-role="refresh">查询</button>
        <button class="btn" data-role="export">导出 CSV</button>
        <button class="btn" data-role="excel">导出 Excel</button>
        <button class="btn" data-role="print">打印</button>
        <button class="btn" data-role="pdf">导出 PDF</button>
      </div>
    </div>
    <div class="card">
      <div class="card-head">
        <h3 data-role="title">往来对账单</h3>
      </div>
      <table class="table" data-role="summary"></table>
    </div>
    <div class="card">
      <table class="table" data-role="lines"></table>
    </div>`;
}

function statementSummaryHtml(result) {
  return `
    <thead><tr><th>期初余额（元）</th><th>本期增加（元）</th>
      <th>本期减少（元）</th><th>其中撤销（元）</th><th>期间核销净额（元）</th>
      <th>期末余额（元）</th></tr></thead>
    <tbody><tr>
      <td>${money(result.opening_cents)}</td>
      <td>${money(result.increase_cents)}</td>
      <td>${money(result.decrease_cents)}</td>
      <td>${result.reverse_count ? money(result.reverse_cents) + "（" + result.reverse_count + " 笔）" : "—"}</td>
      <td class="${result.settle_net_cents < 0 ? "negative" : ""}">${money(result.settle_net_cents)}</td>
      <td>${money(result.closing_cents)}</td>
    </tr></tbody>`;
}

function statementLinesHtml(lines) {
  if (!lines.length) {
    return `<tbody><tr><td class="empty" colspan="7">该期间没有发生额</td></tr></tbody>`;
  }
  return `<thead><tr><th>日期</th><th>类型</th><th>单号</th><th>摘要</th>
       <th>增加（元）</th><th>减少（元）</th><th>余额（元）</th></tr></thead>
     <tbody>${lines
       .map(
         (line) => `<tr${line.is_reverse ? ' class="reverse-row"' : ""}>
           <td>${escapeHtml(line.date)}</td>
           <td>${escapeHtml(line.kind_label)}</td>
           <td>${escapeHtml(line.doc_no)}</td>
           <td>${escapeHtml(line.summary)}</td>
           <td>${line.increase_cents ? money(line.increase_cents) : "—"}</td>
           <td>${line.decrease_cents ? money(line.decrease_cents) : "—"}</td>
           <td>${money(line.balance_cents)}</td>
         </tr>`
       )
       .join("")}</tbody>`;
}

export function renderStatement(ctx, result) {
  ctx.title.textContent =
    (result.partner_name || "未命名往来单位") +
    (result.direction === -1 ? " 应付对账单" : " 应收对账单");
  ctx.summaryTable.innerHTML = statementSummaryHtml(result);
  ctx.linesTable.innerHTML = statementLinesHtml(result.lines);
}
