/* app/salesreport_view.js：销售报表骨架、汇总/明细表与分页渲染。 */
import { emptyRow, escapeHtml, money } from "./core_format.js";

export function salesReportPageHtml(monthStart, today) {
  return `
      <div class="page-head">
        <div>
          <h2>销售报表</h2>
          <p class="page-sub">只计已审核的销售出库与销售退货；期间按单据日期，退货冲减；毛利按出库时的移动加权成本</p>
        </div>
        <div class="toolbar">
          <button class="btn" data-role="refresh">查询</button>
          <button class="btn" data-role="export">导出 CSV</button>
          <button class="btn" data-role="excel">导出 Excel</button>
          <button class="btn" data-role="print">打印</button>
          <button class="btn" data-role="pdf">导出 PDF</button>
        </div>
      </div>
      <div class="card filters">
        <label class="field"><span>期间从</span><input type="date" data-role="from" value="${monthStart}" /></label>
        <label class="field"><span>期间到</span><input type="date" data-role="to" value="${today}" /></label>
        <label class="field"><span>客户</span><select data-role="customer"></select></label>
        <label class="field"><span>业务员</span><select data-role="salesperson"></select></label>
        <label class="field"><span>商品</span><select data-role="item"></select></label>
        <label class="field"><span>仓库</span><select data-role="warehouse"></select></label>
      </div>
      <div class="card">
        <div class="card-head">
          <div class="tabs">
            <button class="tab active" data-role="dim-customer">按客户</button>
            <button class="tab" data-role="dim-salesperson">按业务员</button>
          </div>
          <span class="page-sub" data-role="summary-hint"></span>
        </div>
        <table class="table" data-role="summary"></table>
      </div>
      <div class="card">
        <div class="card-head">
          <h3>明细</h3>
          <span class="page-sub" data-role="detail-hint"></span>
          <div class="pager" data-role="pager"></div>
        </div>
        <table class="table" data-role="detail"></table>
      </div>`;
}

function salesSummaryHeader(bySalesperson) {
  return bySalesperson
    ? "<th>业务员</th><th>单数</th><th>客户数</th><th>销售数量</th><th>销售额（元）</th><th>退货额（元）</th><th>净销售额（元）</th><th>成本（元）</th><th>毛利（元）</th><th>毛利率</th><th>销售额占比</th>"
    : "<th>客户</th><th>单数</th><th>销售数量</th><th>销售额（元）</th><th>退货额（元）</th><th>净销售额（元）</th><th>成本（元）</th><th>毛利（元）</th><th>毛利率</th><th>销售额占比</th>";
}

function salesSummaryRow(row, bySalesperson) {
  return `<tr>
    <td>${escapeHtml(row.name)}</td>
    <td>${row.orders}</td>
    ${bySalesperson ? `<td>${row.customers}</td>` : ""}
    <td>${row.qty}</td>
    <td>${money(row.sales_cents)}</td>
    <td>${money(row.return_cents)}</td>
    <td>${money(row.net_cents)}</td>
    <td>${money(row.cost_cents)}</td>
    <td>${money(row.profit_cents)}</td>
    <td>${escapeHtml(row.margin)}</td>
    <td>${escapeHtml(row.ratio)}</td>
  </tr>`;
}

function salesSummaryTotal(totals, bySalesperson) {
  return `<tr class="total-row">
    <td>合计</td><td>${totals.orders || 0}</td>
    ${bySalesperson ? "<td>—</td>" : ""}
    <td>${totals.qty || "0"}</td>
    <td>${money(totals.sales_cents)}</td>
    <td>${money(totals.return_cents)}</td>
    <td>${money(totals.net_cents)}</td>
    <td>${money(totals.cost_cents)}</td>
    <td>${money(totals.profit_cents)}</td>
    <td>${escapeHtml(totals.margin || "—")}</td>
    <td>100.00%</td>
  </tr>`;
}

export function renderSalesSummary(ctx, result) {
  const bySalesperson = ctx.dimension === "salesperson";
  const rows = result.rows || [];
  const totals = result.totals || {};
  ctx.summaryTable.innerHTML = !rows.length
    ? emptyRow("该期间没有销售数据", bySalesperson ? 11 : 10)
    : `<thead><tr>${salesSummaryHeader(bySalesperson)}</tr></thead><tbody>${rows
        .map((row) => salesSummaryRow(row, bySalesperson))
        .join("")}${salesSummaryTotal(totals, bySalesperson)}</tbody>`;
  ctx.summaryHint.textContent = `共 ${rows.length} 组；毛利率 = 毛利 ÷ 净销售额，净销售额为 0 时显示「—」`;
}

function salesDetailHeader(bySalesperson) {
  return bySalesperson
    ? "<th>日期</th><th>单号</th><th>业务员</th><th>客户</th><th>数量</th><th>金额（元）</th><th>毛利（元）</th>"
    : "<th>日期</th><th>单号</th><th>客户</th><th>商品编码</th><th>商品名称</th><th>规格</th><th>数量</th><th>单价（元）</th><th>金额（元）</th><th>成本（元）</th><th>毛利（元）</th>";
}

function salesDetailPartyCells(row, bySalesperson) {
  if (bySalesperson) {
    return `<td>${escapeHtml(row.salesperson)}</td><td>${escapeHtml(row.customer)}</td>`;
  }
  return `<td>${escapeHtml(row.customer)}</td><td>${escapeHtml(row.item_code)}</td>
    <td>${escapeHtml(row.item_name)}</td><td>${escapeHtml(row.spec)}</td>`;
}

function salesDetailRow(row, bySalesperson) {
  return `<tr>
    <td>${escapeHtml(row.date)}</td>
    <td>${escapeHtml(row.doc_no)}</td>
    ${salesDetailPartyCells(row, bySalesperson)}
    <td>${row.qty}</td>
    ${bySalesperson ? "" : `<td>${money(row.price_cents)}</td>`}
    <td>${money(row.amount_cents)}</td>
    ${bySalesperson ? "" : `<td>${money(row.cost_cents)}</td>`}
    <td>${money(row.profit_cents)}</td>
  </tr>`;
}

function salesDetailTotal(totals, bySalesperson) {
  return `<tr class="total-row">
    <td>合计</td><td>—</td><td>—</td>
    ${bySalesperson ? "" : "<td>—</td><td>—</td><td>—</td>"}
    <td>${totals.qty || "0"}</td>
    ${bySalesperson ? "" : "<td>—</td>"}
    <td>${money(totals.amount_cents)}</td>
    ${bySalesperson ? "" : `<td>${money(totals.cost_cents)}</td>`}
    <td>${money(totals.profit_cents)}</td>
  </tr>`;
}

export function renderSalesReportPager(element, total, current, onChange, pageSize) {
  if (total <= pageSize) {
    element.innerHTML = "";
    return;
  }
  const pages = Math.max(1, Math.ceil(total / pageSize));
  element.innerHTML = `<button class="btn" type="button" data-page="${current - 1}" ${
    current <= 1 ? "disabled" : ""
  }>上一页</button><span>第 ${current} / ${pages} 页</span>
    <button class="btn" type="button" data-page="${current + 1}" ${
      current >= pages ? "disabled" : ""
    }>下一页</button>`;
  element.onclick = (event) => {
    const button = event.target.closest("button[data-page]");
    if (!button || button.disabled) return;
    const next = Number(button.dataset.page);
    if (next >= 1 && next <= pages) onChange(next);
  };
}

export function renderSalesDetail(ctx, result, onPage) {
  const bySalesperson = ctx.dimension === "salesperson";
  const rows = result.rows || [];
  const totals = result.totals || {};
  ctx.detailTable.innerHTML = !rows.length
    ? emptyRow("该期间没有明细", bySalesperson ? 7 : 11)
    : `<thead><tr>${salesDetailHeader(bySalesperson)}</tr></thead><tbody>${rows
        .map((row) => salesDetailRow(row, bySalesperson))
        .join("")}${salesDetailTotal(totals, bySalesperson)}</tbody>`;
  const total = Number(result.total || 0);
  const offset = Number(result.offset || 0);
  ctx.detailHint.textContent =
    total > rows.length
      ? `共 ${total} 行，当前显示第 ${offset + 1}–${offset + rows.length} 行；导出始终全量`
      : `共 ${total} 行`;
  renderSalesReportPager(ctx.pager, total, ctx.page, onPage, ctx.pageSize);
}
