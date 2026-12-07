/* app/documents_list_view.js：单据列表的筛选区结构、DOM 引用与表格渲染。
 * 由 documents.js 拆出；保持原有 data-role 与中文文案不变。
 */
import { escapeHtml, money } from "./core_format.js";

export function documentListShellHtml() {
  return `
      <form class="filters" data-role="doc-filters">
        <label class="field"><span>关键词</span>
          <input type="text" data-field="keyword" placeholder="单号 / 往来单位 / 业务员" />
        </label>
        <label class="field"><span>开始日期</span><input type="date" data-field="date-from" /></label>
        <label class="field"><span>结束日期</span><input type="date" data-field="date-to" /></label>
        <label class="field"><span>状态</span>
          <select data-field="status">
            <option value="">全部</option>
            <option value="draft">草稿</option>
            <option value="approved">已审核</option>
            <option value="reversed">已反审核</option>
          </select>
        </label>
        <div class="form-actions">
          <button class="btn" type="button" data-role="amount-toggle">金额</button>
          <button class="btn primary" type="submit">查询</button>
          <button class="btn" type="button" data-role="filter-reset">重置</button>
        </div>
      </form>
      <form class="filters" data-role="amount-fields" hidden>
        <label class="field"><span>金额下限（元）</span>
          <input type="text" inputmode="decimal" data-field="amount-min" placeholder="0.00" />
        </label>
        <label class="field"><span>金额上限（元）</span>
          <input type="text" inputmode="decimal" data-field="amount-max" placeholder="不限" />
        </label>
      </form>
      <p class="page-sub" data-role="doc-summary"></p>
      <table class="table" data-role="documents"></table>
      <div class="form-actions">
        <button class="btn" type="button" data-role="prev">上一页</button>
        <span class="page-sub" data-role="doc-page"></span>
        <button class="btn" type="button" data-role="next">下一页</button>
      </div>`;
}

export function documentFilterRefs(mount) {
  const filters = mount.querySelector('[data-role="doc-filters"]');
  const amountFields = mount.querySelector('[data-role="amount-fields"]');
  return {
    filters,
    amountFields,
    amountToggle: mount.querySelector('[data-role="amount-toggle"]'),
    keywordInput: filters.querySelector('[data-field="keyword"]'),
    dateFromInput: filters.querySelector('[data-field="date-from"]'),
    dateToInput: filters.querySelector('[data-field="date-to"]'),
    statusField: filters.querySelector('[data-field="status"]'),
    amountMinInput: amountFields.querySelector('[data-field="amount-min"]'),
    amountMaxInput: amountFields.querySelector('[data-field="amount-max"]'),
    summary: mount.querySelector('[data-role="doc-summary"]'),
    table: mount.querySelector('[data-role="documents"]'),
    pageInfo: mount.querySelector('[data-role="doc-page"]'),
    prevButton: mount.querySelector('[data-role="prev"]'),
    nextButton: mount.querySelector('[data-role="next"]'),
  };
}

export function renderDocumentList(state, refs, columns, emptyText) {
  const pages = Math.max(1, Math.ceil(state.totalCount / state.pageSize));
  state.page = Math.min(Math.max(1, state.page), pages);
  refs.summary.textContent =
    "共 " + state.totalCount + " 张，合计金额 " + money(state.totalAmountCents) + " 元";
  refs.pageInfo.textContent = "第 " + state.page + " / " + pages + " 页";
  refs.prevButton.disabled = state.page <= 1;
  refs.nextButton.disabled = state.page >= pages;
  if (!state.rows.length) {
    refs.table.innerHTML = `<tbody><tr><td class="empty">${escapeHtml(emptyText)}</td></tr></tbody>`;
    return;
  }
  refs.table.innerHTML = `
        <thead><tr>${columns
          .map((column) => `<th${column.actions ? ' class="actions"' : ""}>${escapeHtml(column.title)}</th>`)
          .join("")}</tr></thead>
        <tbody>${state.rows
          .map(
            (doc) => `<tr data-id="${doc.id}">${columns
              .map(
                (column) =>
                  `<td${column.actions ? ' class="actions"' : ""}>${column.cell(doc)}</td>`
              )
              .join("")}</tr>`
          )
          .join("")}</tbody>`;
}
