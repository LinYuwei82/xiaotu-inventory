/* app/system.js：恢复向导、关于页与导航配置。
 * 由原 web/app.js 按职责拆出，供本模块与入口共同加载。
 */
import { showNotice } from "./core_state.js";
import { escapeHtml } from "./core_format.js";
import { api } from "./core_api.js";
import { formatBytes } from "./update_normalize.js";
import { renderUpdateCard } from "./update_render.js";
import {
  loadRestoreBackups,
  loadRestoreResult,
  restoreContext,
  restorePageHtml,
} from "./system_restore.js";

export async function restorePage(mount) {
  mount.innerHTML = restorePageHtml();
  const ctx = restoreContext(mount);
  mount.querySelector('[data-role="reload"]').addEventListener("click", () => loadRestoreBackups(ctx));
  await Promise.all([loadRestoreResult(ctx), loadRestoreBackups(ctx)]);
}

function aboutPageHtml() {
  return `
    <div class="page-head">
      <div>
        <img src="/icons/about-512.png" alt="小兔进销存" width="64" height="64"
             style="display:block;margin-bottom:10px;border-radius:15px" />
        <h2>关于与诊断</h2>
        <p class="page-sub">只读信息，可直接复制贴给维护人员；不包含口令、密钥或会话令牌</p>
      </div>
      <button class="btn" type="button" data-role="copy">复制诊断信息</button>
    </div>
    <div class="card" data-role="body">正在读取…</div>
    <div class="card" data-role="update" style="margin-top:12px">正在读取更新状态…</div>`;
}

function diagnosticRows(data) {
  const mode = data.mode === "local" ? "单机版" : "网络版";
  const edition = data.edition || {};
  const build = data.build || {};
  return [
    ["应用", `${data.app} ${data.version}`],
    ["运行形态", `${mode}（${edition.label || edition.code || "—"} / ${edition.code || "—"}）`],
    ["schema", `v${data.schema_version}，迁移 ${data.migrations} 条`],
    ["构建", `${build.profile || "—"} · ${build.compiler || "—"}`],
    ["构建时间", `${build.date || "—"} ${build.time || "—"}`],
    ["数据目录", data.data_dir || "—"],
    ["数据库文件", `${data.database_path || "—"}（${formatBytes(data.database_bytes)}）`],
    ["备份目录", data.backup_dir || "—"],
    ["监听", data.listen || "—"],
    ["当前用户", `${data.user || "—"}（${data.role || "—"}）`],
  ];
}

function diagnosticsHtml(rows) {
  return `<table class="table"><tbody>${rows
    .map(
      ([label, value]) =>
        `<tr><th style="width: 120px">${escapeHtml(label)}</th><td>${escapeHtml(value)}</td></tr>`
    )
    .join("")}</tbody></table>`;
}

async function copyDiagnostics(text) {
  if (!text) {
    showNotice("诊断信息尚未读取成功", "error");
    return;
  }
  try {
    await navigator.clipboard.writeText(text);
  } catch (error) {
    const area = document.createElement("textarea");
    area.value = text;
    document.body.appendChild(area);
    area.select();
    document.execCommand("copy");
    area.remove();
  }
  showNotice("诊断信息已复制", "ok");
}

export async function aboutPage(mount) {
  mount.innerHTML = aboutPageHtml();
  const body = mount.querySelector('[data-role="body"]');
  let diagnosticText = "";
  try {
    const rows = diagnosticRows(await api("GET", "/api/diagnostics"));
    body.innerHTML = diagnosticsHtml(rows);
    diagnosticText = rows.map(([label, value]) => `${label}：${value}`).join("\n");
  } catch (error) {
    body.innerHTML = `<p class="empty">${escapeHtml(error.message)}</p>`;
  }
  mount.querySelector('[data-role="copy"]').addEventListener("click", () => copyDiagnostics(diagnosticText));
  await renderUpdateCard(mount);
}

// ---------- 导航与启动 ----------

// 二级导航：组只影响展示，页面 key 与权限判定不变。
// 报表的归属还没定，先作为顶层入口，不放进任何组。
export const NAV_GROUPS = [
  { key: "purchase", title: "采购" },
  { key: "sales", title: "销售" },
  { key: "stock", title: "库存" },
  { key: "finance", title: "财务" },
  { key: "master", title: "基础资料" },
  { key: "system", title: "系统" },
];
// 一级顺序：组与顶层页面可以交错；没有列出的组或页面按原顺序补在后面。
export const NAV_LAYOUT = [
  { type: "group", key: "purchase" },
  { type: "group", key: "sales" },
  { type: "group", key: "stock" },
  { type: "group", key: "finance" },
  { type: "page", key: "dashboard" },
  { type: "page", key: "sales-report" },
  { type: "page", key: "reports" },
  { type: "group", key: "master" },
  { type: "group", key: "system" },
];
