/* app/salesreport.js：销售报表页面上下文、加载编排与经营看板。 */
import { showNotice } from "./core_state.js";
import { emptyRow, escapeHtml, money } from "./core_format.js";
import { api } from "./core_api.js";
import { salesReportPageHtml, renderSalesSummary, renderSalesDetail } from "./salesreport_view.js";
import { fetchSalesReport, loadSalesFilterOptions } from "./salesreport_data.js";
import { bindSalesReportEvents, changeSalesPage } from "./salesreport_events.js";

function salesReportContext(mount, dimension) {
  const role = (name) => mount.querySelector(`[data-role="${name}"]`);
  return {
    mount,
    fromInput: role("from"),
    toInput: role("to"),
    customerSelect: role("customer"),
    salespersonSelect: role("salesperson"),
    itemSelect: role("item"),
    warehouseSelect: role("warehouse"),
    summaryTable: role("summary"),
    detailTable: role("detail"),
    summaryHint: role("summary-hint"),
    detailHint: role("detail-hint"),
    pager: role("pager"),
    dimCustomer: role("dim-customer"),
    dimSalesperson: role("dim-salesperson"),
    dimension,
    page: 1,
    pageSize: 200,
  };
}

export async function salesReportPage(mount) {
  const today = new Date().toISOString().slice(0, 10);
  const monthStart = today.slice(0, 7) + "-01";
  mount.innerHTML = salesReportPageHtml(monthStart, today);
  const ctx = salesReportContext(mount, "customer");
  ctx.reload = async () => {
    showNotice("");
    const { summary, detail } = await fetchSalesReport(ctx);
    renderSalesSummary(ctx, summary);
    renderSalesDetail(ctx, detail, (next) => changeSalesPage(ctx, next));
  };

  await loadSalesFilterOptions(ctx);
  bindSalesReportEvents(ctx);
  await ctx.reload();
}

function dashboardCard(title, value, note) {
  return `<div class="card metric"><span class="metric-label">${escapeHtml(
    title
  )}</span><strong>${escapeHtml(value)}</strong><span class="page-sub">${escapeHtml(
    note || ""
  )}</span></div>`;
}

function renderDashboardCards(cards, data) {
  cards.innerHTML =
    dashboardCard(
      "今日销售额",
      money(data.today.net_cents),
      `出库 ${money(data.today.sales_cents)}，退货 ${money(data.today.return_cents)}`
    ) +
    dashboardCard("今日毛利", money(data.today.profit_cents), `成本 ${money(data.today.cost_cents)}`) +
    dashboardCard("本月销售额", money(data.month.net_cents), `${data.month_start} 至 ${data.as_of}`) +
    dashboardCard("本月毛利", money(data.month.profit_cents), `成本 ${money(data.month.cost_cents)}`) +
    dashboardCard("库存总额", money(data.stock_value_cents), "按当前结存金额");
}

function renderDashboardDebtors(debtors, rows) {
  debtors.innerHTML = !rows.length
    ? emptyRow("暂无应收欠款", 3)
    : `<thead><tr><th>客户</th><th>未核销应收（元）</th></tr></thead><tbody>${rows
        .map(
          (row) =>
            `<tr><td>${escapeHtml(row.name)}</td><td>${money(row.outstanding_cents)}</td></tr>`
        )
        .join("")}</tbody>`;
}

export async function dashboardPage(mount) {
  mount.innerHTML = `
      <div class="page-head">
        <div>
          <h2>经营看板</h2>
          <p class="page-sub">今日 / 本月按单据日期归属；退货冲减销售额；毛利按出库时的移动加权成本；库存总额取当前结存</p>
        </div>
        <button class="btn" data-role="refresh">刷新</button>
      </div>
      <div class="dashboard-grid" data-role="cards"></div>
      <div class="card">
        <div class="card-head"><h3>应收欠款 Top 10</h3><span class="page-sub">按客户未核销应收合计降序</span></div>
        <table class="table" data-role="debtors"></table>
      </div>`;
  const cards = mount.querySelector('[data-role="cards"]');
  const debtors = mount.querySelector('[data-role="debtors"]');

  async function reload() {
    showNotice("");
    const data = await api("GET", "/api/reports/dashboard");
    renderDashboardCards(cards, data);
    renderDashboardDebtors(debtors, data.top_debtors || []);
  }

  mount.querySelector('[data-role="refresh"]').addEventListener("click", () => {
    reload().catch((error) => showNotice(error.message, "error"));
  });
  await reload();
}
