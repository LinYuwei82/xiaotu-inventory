/* app/salesreport_data.js：销售报表筛选选项、查询串与汇总/明细加载。 */
import { escapeHtml, itemOptionText } from "./core_format.js";
import { api } from "./core_api.js";

function option(value, label) {
  return `<option value="${value}">${escapeHtml(label)}</option>`;
}

export async function loadSalesFilterOptions(ctx) {
  const [customers, employees, items, warehouses] = await Promise.all([
    api("GET", "/api/customers"),
    api("GET", "/api/employees"),
    api("GET", "/api/items"),
    api("GET", "/api/warehouses"),
  ]);
  ctx.customerSelect.innerHTML =
    option("0", "全部客户") +
    customers.map((row) => option(row.id, row.code + " " + row.name)).join("");
  ctx.salespersonSelect.innerHTML =
    option("0", "全部业务员") +
    employees
      .map((row) =>
        option(row.id, row.code + " " + row.name + (row.status ? "" : "（停用）"))
      )
      .join("");
  ctx.itemSelect.innerHTML =
    option("0", "全部商品") +
    items.map((row) => option(row.id, itemOptionText(row))).join("");
  ctx.warehouseSelect.innerHTML =
    option("0", "全部仓库") +
    warehouses.map((row) => option(row.id, row.code + " " + row.name)).join("");
}

export function salesQuery(ctx, extra) {
  return (
    "?from=" +
    encodeURIComponent(ctx.fromInput.value) +
    "&to=" +
    encodeURIComponent(ctx.toInput.value) +
    "&customer_id=" +
    encodeURIComponent(ctx.customerSelect.value) +
    "&salesperson_id=" +
    encodeURIComponent(ctx.salespersonSelect.value) +
    "&item_id=" +
    encodeURIComponent(ctx.itemSelect.value) +
    "&warehouse_id=" +
    encodeURIComponent(ctx.warehouseSelect.value) +
    "&dimension=" +
    ctx.dimension +
    (extra || "")
  );
}

export async function fetchSalesReport(ctx) {
  const [summary, detail] = await Promise.all([
    api("GET", "/api/reports/sales-summary" + salesQuery(ctx)),
    api(
      "GET",
      "/api/reports/sales-detail" +
        salesQuery(ctx, "&limit=" + ctx.pageSize + "&offset=" + (ctx.page - 1) * ctx.pageSize)
    ),
  ]);
  return { summary, detail };
}
