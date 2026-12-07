/* app/stock_recalc.js：移动加权成本重算差异与成本调整草稿。 */
import { can, showNotice } from "./core_state.js";
import { escapeHtml, money, qtyIsNegative, qtyText } from "./core_format.js";
import { api } from "./core_api.js";

function recalcRowHtml(row) {
  const qtyDiff = qtyText(row.qty_diff) !== "0";
  const action = qtyDiff
    ? '<span class="page-sub">请用盘点单</span>'
    : can("document.write")
    ? `<button class="btn small" data-adjust-draft="${row.item_id}|${row.warehouse_id}">生成调整草稿</button>`
    : "";
  return `<tr>
    <td>${escapeHtml(row.item_code + " " + row.item_name)}</td>
    <td>${escapeHtml(row.warehouse_name)}</td>
    <td class="${qtyIsNegative(row.book_qty) ? "negative" : ""}">${qtyText(row.book_qty)}</td>
    <td class="${qtyIsNegative(row.replay_qty) ? "negative" : ""}">${qtyText(row.replay_qty)}</td>
    <td class="${qtyDiff ? "negative" : ""}">${qtyText(row.qty_diff)}</td>
    <td>${money(row.book_amount_cents)}</td>
    <td>${money(row.replay_amount_cents)}</td>
    <td class="${row.amount_diff_cents !== 0 ? "negative" : ""}">${money(row.amount_diff_cents)}</td>
    <td>${action}</td>
  </tr>`;
}

function recalcTableHtml(result) {
  if (!result.differences.length) {
    return '<tbody><tr><td class="empty">账面结存与重算结果一致</td></tr></tbody>';
  }
  return `
    <thead><tr><th>商品</th><th>仓库</th><th>账面数量</th><th>重算数量</th><th>数量差</th>
      <th>账面金额（元）</th><th>重算金额（元）</th><th>金额差（元）</th><th>处理</th></tr></thead>
    <tbody>${result.differences.map(recalcRowHtml).join("")}</tbody>`;
}

async function createAdjustmentDraft(button) {
  const [itemId, warehouseId] = button.dataset.adjustDraft.split("|");
  try {
    const created = await api("POST", "/api/cost-adjustments/drafts", {
      lines: [
        {
          item_id: Number(itemId),
          warehouse_id: Number(warehouseId),
          reason: "成本重算差异",
        },
      ],
    });
    showNotice("已生成成本调整草稿 " + (created.doc_no || ""), "ok");
  } catch (error) {
    showNotice(error.message, "error");
  }
}

export async function runCostRecalc(ctx) {
  try {
    const result = await api(
      "GET",
      "/api/stock/cost-recalc" + (ctx.itemFilter ? "?item_id=" + ctx.itemFilter : "")
    );
    ctx.recalcSummary.textContent =
      `读取 ${result.ledger_rows} 条流水，核对 ${result.item_count} 个商品/仓库组合，` +
      `差异 ${result.difference_count} 条（数量差异 ${result.qty_difference_count} 条）`;
    ctx.recalcTable.innerHTML = recalcTableHtml(result);
    ctx.recalcTable.querySelectorAll("[data-adjust-draft]").forEach((button) => {
      button.addEventListener("click", () => createAdjustmentDraft(button));
    });
  } catch (error) {
    showNotice(error.message, "error");
  }
}
