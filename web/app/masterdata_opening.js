/* app/masterdata_opening.js：期初导入页（库存/应收/应付/资金账户）。
 * 由 masterdata.js 拆出，供 pages.js 与入口共同加载。
 */
import { showNotice } from "./core_state.js";
import { escapeHtml } from "./core_format.js";
import { api } from "./core_api.js";
import {
  downloadOpeningTemplate,
  runOpeningImport,
  selectOpeningFile,
} from "./masterdata_opening_import.js";

function openingPageHtml() {
  return `
    <div class="page-head">
      <div>
        <h2>期初导入</h2>
        <p class="page-sub">只做库存、应收、应付、资金账户四类期初；有业务流水后不再允许导入，需要重来须清空数据目录重建</p>
      </div>
      <button class="btn" data-role="refresh">刷新</button>
    </div>
    <div data-role="list"></div>`;
}

function openingCardsHtml(status) {
  return status
    .map(
      (item) => `<div class="card">
        <div class="card-head">
          <h3>${escapeHtml(item.label)}</h3>
          <span class="page-sub">${item.allowed ? "可导入" : escapeHtml(item.reason)}</span>
        </div>
        <div class="form-actions">
          <button class="btn" data-role="template" data-kind="${escapeHtml(item.kind)}">下载模板</button>
          <button class="btn primary" data-role="import" data-kind="${escapeHtml(item.kind)}"
            ${item.allowed ? "" : "disabled"}>导入</button>
        </div>
      </div>`
    )
    .join("");
}

async function handleOpeningClick(ctx, button) {
  const kind = button.dataset.kind;
  if (button.dataset.role === "template") {
    try {
      await downloadOpeningTemplate(kind);
    } catch (error) {
      showNotice(error.message, "error");
    }
    return;
  }
  if (button.dataset.role !== "import") return;
  const file = await selectOpeningFile(ctx.mount);
  if (file) await runOpeningImport(kind, file, ctx.reload);
}

// 期初导入：库存 / 应收 / 应付 / 资金账户四类，有业务流水后服务端会拒绝。
export async function openingPage(mount) {
  const ctx = { mount, status: [] };
  mount.innerHTML = openingPageHtml();
  ctx.list = mount.querySelector('[data-role="list"]');
  ctx.reload = async () => {
    ctx.status = await api("GET", "/api/openings/status");
    ctx.list.innerHTML = openingCardsHtml(ctx.status);
  };
  ctx.list.addEventListener("click", async (event) => {
    const button = event.target.closest("button");
    if (!button) return;
    await handleOpeningClick(ctx, button);
  });
  mount.querySelector('[data-role="refresh"]').addEventListener("click", () => ctx.reload());
  await ctx.reload();
}
