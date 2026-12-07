/* app/update_render_server.js：浏览器访问时的服务端更新卡片渲染与动作。
 * 由 update_render.js 拆出：检查、下载、安装都在服务端完成，前端只展示结果与发起动作。
 */
import { can, showNotice } from "./core_state.js";
import { escapeHtml } from "./core_format.js";
import { askConfirm } from "./core_dialog.js";
import { api } from "./core_api.js";
import { formatBytes, mandatoryActive, mandatoryReasonText } from "./update_normalize.js";

export async function renderServerUpdateCard(card) {
  const canManage = can("setting.write");
  const state = { polling: false };

  async function refresh() {
    const data = await api("GET", "/api/update/status");
    card.innerHTML = serverCardHtml(data, canManage);
    bindServerCardControls(card, data, { refresh, poll });
    return data;
  }

  async function poll() {
    if (state.polling) return;
    state.polling = true;
    try {
      for (;;) {
        if (!document.body.contains(card)) return;
        const data = await refresh();
        if (!data.download || data.download.state !== "running") return;
        await new Promise((resolve) => setTimeout(resolve, 2000));
      }
    } catch (error) {
      showNotice(error.message, "error");
    } finally {
      state.polling = false;
    }
  }

  try {
    await refresh();
  } catch (error) {
    card.innerHTML = `<p class="empty">${escapeHtml(error.message)}</p>`;
  }
}

function serverStatusText(data) {
  if (!data.configured) return "未配置更新源（[update] manifest_url / manifest_file 为空）";
  if (data.error) return "检查失败：" + data.error.message;
  if (data.update_available && data.latest) {
    return `发现新版本 ${data.latest.version}（构建 ${data.latest.build}）`;
  }
  if (data.up_to_date) return "已是最新版本";
  return "当前无需更新（" + data.code + "）";
}

function serverStatusRows(data) {
  const latest = data.latest;
  return [
    ["当前版本", `${data.current.version}（构建 ${data.current.build}，schema v${data.current.schema_version}）`],
    ["最新版本", latest ? `${latest.version}（构建 ${latest.build}）` : "—"],
    ["发布日期", latest && latest.published_at ? latest.published_at : "—"],
    ["状态", serverStatusText(data)],
    [
      "清单来源",
      data.manifest_source === "network"
        ? "厂商更新源（本次已刷新）"
        : data.manifest_source === "cache"
          ? "本地缓存" + (data.manifest_stale ? "（网络不可用，已回退）" : "")
          : data.manifest_source === "file"
            ? "本地清单文件"
            : "—",
    ],
    [
      "后台策略",
      `${data.auto_check === false ? "自动检查已关闭" : "自动检查已开启"}；` +
        `${data.prefetch === false ? "不自动下载" : "发现新版本自动下载"}（config.toml）`,
    ],
    ["安装 ID", data.install_id || "—"],
  ];
}

function serverMandatoryNoticeHtml(data) {
  if (!data.update_available || !data.mandatory) return "";
  // 强制升级：服务端 min_supported_version 或清单 mandatory 都会置位；
  // 设了期限时，截止前仍按普通更新提示，到期才阻塞。
  const mandatoryReason = mandatoryReasonText(data.mandatory_reason || "");
  const deadlineRaw = data.pending_deadline || data.mandatory_deadline || "";
  const forceNow = mandatoryActive({
    mandatory: data.mandatory,
    update_available: data.update_available,
    pending_deadline: deadlineRaw,
  });
  const suffix = forceNow
    ? "此更新已到截止时间，不能跳过。"
    : deadlineRaw
      ? `请在 ${escapeHtml(deadlineRaw)} 前完成升级，到期后将无法跳过。`
      : "";
  return `<div class="notice ${forceNow ? "error" : "warn"}" style="margin:0 0 10px">
               <strong>${forceNow ? "必须升级" : "计划升级"}</strong>：${
                 mandatoryReason ? escapeHtml(mandatoryReason) + "，" : ""
               }当前版本需升级到 ${escapeHtml(
                 data.latest ? data.latest.version : "新版本"
               )}。${suffix}
             </div>`;
}

function serverDownloadLine(download) {
  if (download.state === "running") return "正在下载并校验安装包…";
  if (download.state === "done") {
    return `已下载并校验：${download.file}（${formatBytes(download.bytes)}）`;
  }
  if (download.state === "canceled") return "已取消本次下载，可重新下载";
  if (download.state === "failed") {
    return `下载或校验失败：${download.message || download.code || ""}`;
  }
  return "";
}

function serverActionButtonsHtml(data, canManage) {
  if (!canManage) return "";
  const download = data.download || {};
  return `<button class="btn" type="button" data-role="download" ${
    data.update_available && download.state !== "running" ? "" : "disabled"
  }>下载并校验</button>
                 ${
                   download.state === "running"
                     ? `<button class="btn" type="button" data-role="cancel">取消下载</button>`
                     : ""
                 }
                 <button class="btn primary" type="button" data-role="install" ${
                   data.update_available && download.state === "done" ? "" : "disabled"
                 }>安装更新</button>`;
}

function serverCardHtml(data, canManage) {
  const rows = serverStatusRows(data);
  if (data.manifest_warning) {
    rows.push(["清单提示", data.manifest_warning]);
  }
  const mandatory = serverMandatoryNoticeHtml(data);
  const downloadLine = serverDownloadLine(data.download || {});
  return `
        <div class="page-head" style="margin-bottom:8px">
          <div>
            <h2>软件更新</h2>
            <p class="page-sub">安装会退出服务、自动替换程序并重启；替换失败自动回滚旧版本</p>
          </div>
        </div>
        ${mandatory}
        <table class="table"><tbody>${rows
          .map(
            ([label, value]) =>
              `<tr><th style="width: 120px">${escapeHtml(label)}</th><td>${escapeHtml(
                value
              )}</td></tr>`
          )
          .join("")}</tbody></table>
        ${downloadLine ? `<p class="page-sub" style="margin-top:8px">${escapeHtml(downloadLine)}</p>` : ""}
        <div style="display:flex;gap:8px;flex-wrap:wrap;margin-top:12px">
          <button class="btn" type="button" data-role="check">检查更新</button>
          ${serverActionButtonsHtml(data, canManage)}
        </div>`;
}

function bindServerCheck(card, handlers) {
  card.querySelector('[data-role="check"]').addEventListener("click", async () => {
    await handlers.refresh();
    showNotice("已重新检查更新", "ok");
  });
}

function bindServerDownload(card, data, handlers) {
  const downloadButton = card.querySelector('[data-role="download"]');
  if (downloadButton) {
    downloadButton.addEventListener("click", async () => {
      try {
        await api("POST", "/api/update/download", {});
        showNotice("已开始下载，完成后会自动校验", "ok");
        handlers.poll();
      } catch (error) {
        showNotice(error.message, "error");
      }
    });
  }
  const cancelButton = card.querySelector('[data-role="cancel"]');
  if (cancelButton) {
    cancelButton.addEventListener("click", async () => {
      cancelButton.disabled = true;
      try {
        await api("POST", "/api/update/download/cancel", {});
        showNotice("已请求取消下载", "ok");
        handlers.poll();
      } catch (error) {
        showNotice(error.message, "error");
        cancelButton.disabled = false;
      }
    });
  }
}

function bindServerInstall(card, latest) {
  const installButton = card.querySelector('[data-role="install"]');
  if (!installButton) return;
  installButton.addEventListener("click", async () => {
    if (!latest) return;
    const confirmed = await askConfirm(
      `将安装 ${latest.version}（构建 ${latest.build}）。服务会先退出，` +
        "随后自动替换程序并重启；替换失败会回滚旧版本。是否继续？",
      { okText: "安装并重启", cancelText: "取消" }
    );
    if (!confirmed) return;
    try {
      const result = await api("POST", "/api/update/install", { confirm: true });
      installButton.disabled = true;
      showNotice(result.message || "已准备替换，服务即将重启", "ok");
    } catch (error) {
      showNotice(error.message, "error");
    }
  });
}

function bindServerCardControls(card, data, handlers) {
  bindServerCheck(card, handlers);
  bindServerDownload(card, data, handlers);
  bindServerInstall(card, data.latest);
}
