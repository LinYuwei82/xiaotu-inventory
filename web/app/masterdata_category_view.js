/* app/masterdata_category_view.js：商品分类页骨架、树表与上级分类选项。 */
import { escapeHtml } from "./core_format.js";

export function itemCategoryPageHtml(writable) {
  return `
    <div class="page-head">
      <div>
        <h2>商品分类</h2>
        <p class="page-sub">最多三层；停用分类不再出现在新建商品的下拉中，已归属的商品照常显示</p>
      </div>
      <div class="page-actions">
        <button class="btn" data-role="refresh">刷新</button>
        <button class="btn primary" data-role="new" ${writable ? "" : "hidden"}>新增一级分类</button>
      </div>
    </div>
    <div class="card" data-role="form-card" hidden>
      <form class="grid-form" data-role="form">
        <label class="field"><span>上级分类</span><select data-role="parent"></select></label>
        <label class="field"><span>分类名称 *</span><input type="text" data-role="name" required /></label>
        <label class="field"><span>排序</span><input type="number" step="1" data-role="sort" value="0" /></label>
        <label class="checkbox"><input type="checkbox" data-role="status" checked /> 启用</label>
      </form>
      <div class="form-actions">
        <button class="btn primary" type="button" data-role="save">保存</button>
        <button class="btn" type="button" data-role="cancel">取消</button>
      </div>
    </div>
    <div class="card"><table class="table" data-role="table"></table></div>`;
}

export function categoryTableHtml(rows, writable) {
  if (!rows.length) {
    return '<tbody><tr><td class="empty">还没有分类，先建一个一级分类</td></tr></tbody>';
  }
  return `<thead><tr><th>分类名称</th><th>商品数</th><th>排序</th><th>状态</th><th class="actions">操作</th></tr></thead>
    <tbody>${rows
      .map((row) => {
        const indent = "　".repeat(Math.max(0, row.depth - 1));
        return `<tr data-id="${row.id}">
          <td>${indent}${escapeHtml(row.name)}</td>
          <td>${row.item_count}</td>
          <td>${row.sort_order}</td>
          <td>${row.status ? "启用" : "停用"}</td>
          <td class="actions">
            ${writable && row.depth < 3 ? '<button class="link" data-role="add-child">新增子分类</button>' : ""}
            ${writable ? '<button class="link" data-role="edit">编辑</button>' : ""}
            ${writable ? '<button class="link danger" data-role="delete">删除</button>' : ""}
          </td>
        </tr>`;
      })
      .join("")}</tbody>`;
}

export function fillCategoryParents(select, rows, row) {
  // 第三层之下不再提供新建入口；编辑时保留当前上级，避免被下拉截断。
  const parents = rows.filter(
    (item) =>
      item.depth < 3 &&
      (!row || (item.id !== row.id && !item.path.startsWith(row.path)))
  );
  select.innerHTML =
    `<option value="0">一级分类</option>` +
    parents
      .map(
        (item) =>
          `<option value="${item.id}">${"　".repeat(item.depth - 1)}${escapeHtml(item.name)}</option>`
      )
      .join("");
  return parents;
}

export function ensureCurrentCategoryParent(select, parents, row) {
  if (!row || row.parent_id === 0 || parents.some((item) => item.id === row.parent_id)) return;
  select.insertAdjacentHTML(
    "beforeend",
    `<option value="${row.parent_id}">当前上级</option>`
  );
}
