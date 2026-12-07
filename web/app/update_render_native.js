/* app/update_render_native.js：桌面壳内原生更新卡片渲染与动作。
 * 由 update_render.js 拆出；状态归一仍走 update_normalize.js。
 */
import { showNotice } from "./core_state.js";
import { escapeHtml } from "./core_format.js";
import { askConfirm } from "./core_dialog.js";
import { openExternalUrl } from "./core_export.js";
import { nativeUpdatePlatform } from "./update_bridge.js";
import {
  formatBytes,
  mandatoryActive,
  mandatoryReasonText,
  normalizeUpdateStatus,
  versionWithBuild,
  winFailureText,
  winInstallFailureText,
} from "./update_normalize.js";

export function renderNativeUpdate(card, nativeBridge) {
  // P3：壳回调里都是引擎原始 status（+平台扩展键），统一在此归一后再渲染。
  const statusPlatform = nativeUpdatePlatform();
  let installPreparing = false;
  let pollTimer = null;

  function stopPoll() {
    if (pollTimer) {
      clearTimeout(pollTimer);
      pollTimer = null;
    }
  }
  // 下载进度只在页面停留时轮询，离开关于页后定时器自行结束。
  function schedulePoll(status) {
    stopPoll();
    if (!status || status.prefetch_state !== "running") return;
    pollTimer = setTimeout(() => {
      pollTimer = null;
      if (!document.body.contains(card)) return;
      nativeBridge.xiaotuUpdateStatus.postMessage({});
    }, 1500);
  }

  function render(status) {
    status = status || { update_available: false };
    const onPreparing = () => {
      installPreparing = true;
      render(status);
    };
    card.innerHTML = nativeCardHtml(status, installPreparing);
    bindNativeCardControls(card, status, nativeBridge, onPreparing);
    schedulePoll(status);
  }

  bindNativeUpdateCallbacks(render, statusPlatform, nativeBridge, () => {
    installPreparing = false;
  });
  nativeBridge.xiaotuUpdateStatus.postMessage({});
}

function nativeResultText(status) {
  const labels = {
    UPDATE_AVAILABLE: "发现新版本",
    NO_UPDATE: "已是最新版本",
    CHECK_FAILED: "检查失败（网络或清单验签未通过）",
    SKIPPED: "已跳过该版本",
    INCOMPATIBLE_SCHEMA: "版本不兼容，需先升级到中间版本",
    INTERMEDIATE_REQUIRED: "需先安装中间版本",
    OS_UNSUPPORTED: "当前系统版本过低，不能安装该更新",
    INCOMPATIBLE_API: "客户端接口版本不兼容",
    NOT_IN_ROLLOUT: "该版本暂未对当前安装开放（灰度）",
    NOT_CONFIGURED: "未配置更新源",
  };
  const last = status && status.last_result;
  // 防御：后端已明确 update_available=false，但 last_result 还留着上次的
  // UPDATE_AVAILABLE——这种安装后残留状态会让结果文案一直显示「发现新版本」。
  if (!status || status.update_available === false) {
    if (last === "UPDATE_AVAILABLE") return labels["NO_UPDATE"];
  }
  return last ? labels[last] || last : "尚未检查";
}

// 后台预下载状态文案：下载中显示进度，重试与失败显示原因，完成后显示包名与大小。
function nativePrefetchText(status) {
  const state = status && status.prefetch_state;
  const bytes = status && status.prefetch_bytes ? formatBytes(status.prefetch_bytes) : "0 B";
  const total = status && status.prefetch_total ? formatBytes(status.prefetch_total) : "";
  if (state === "running") {
    return total
      ? `正在后台下载 ${status.prefetch_version || ""}（${bytes} / ${total}）`
      : `正在后台下载 ${status.prefetch_version || ""}（${bytes}）`;
  }
  if (state === "done") {
    return `已下载并校验：${status.prefetch_file || ""}（${bytes}）`;
  }
  if (state === "failed") {
    return "后台下载失败：可手动下载";
  }
  if (state === "canceled") {
    return "已取消本次后台下载，可手动下载";
  }
  return "—";
}

function nativeStatusRows(status, sparkle, prefetchRunning) {
  return [
    ["检查通道", status.channel || "stable"],
    [
      "上次检查",
      status.last_check_at ? new Date(status.last_check_at * 1000).toLocaleString() : "—",
    ],
    ["检查结果", nativeResultText(status)],
    [
      "待安装版本",
      status.update_available
        ? versionWithBuild(status.pending_version, status.pending_build)
        : "—",
    ],
    !sparkle && prefetchRunning ? ["后台下载", nativePrefetchText(status)] : null,
    // 灰度白名单按 install_id 命中；放在关于页便于内测用户直接复制给维护人员。
    ["安装 ID", status.install_id || "—"],
  ].filter(Boolean);
}

// 强制升级：到期后阻塞式提示，不提供「跳过此版本」；截止前仍按普通更新提示。
function nativeMandatoryNoticeHtml(status) {
  if (!status.update_available || !status.mandatory) return "";
  const reason = mandatoryReasonText(status.reason);
  const forceNow = mandatoryActive(status);
  const suffix = forceNow
    ? "此更新已到截止时间，不能跳过。"
    : status.pending_deadline
      ? `请在 ${escapeHtml(status.pending_deadline)} 前完成升级，到期后将无法跳过。`
      : "";
  return `<div class="notice ${forceNow ? "error" : "warn"}" style="margin:10px 0">
               <strong>${forceNow ? "必须升级" : "计划升级"}</strong>：${
                 reason ? escapeHtml(reason) + "，" : ""
               }当前版本需升级到 ${escapeHtml(
                 status.pending_version || "新版本"
               )}。${suffix}
             </div>`;
}

function nativeCardHtml(status, installPreparing) {
  const sparkle = status.install_engine === "sparkle";
  const prefetchRunning = status.prefetch_state === "running";
  const rows = nativeStatusRows(status, sparkle, prefetchRunning);
  const mandatory = nativeMandatoryNoticeHtml(status);
  return `
        <div class="page-head" style="margin-bottom:8px">
          <div>
            <h2>软件更新</h2>
            <p class="page-sub">检查与下载均通过签名校验；安装前会再次确认并关闭程序</p>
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
        <div style="display:flex;gap:16px;flex-wrap:wrap;margin-top:10px">
          <label class="checkbox"><input type="checkbox" data-role="auto-check" ${
            status.auto_check ? "checked" : ""
          } /> 自动检查更新</label>
        </div>
        <div style="display:flex;gap:8px;flex-wrap:wrap;margin-top:12px">
          <button class="btn" type="button" data-role="check">检查更新</button>
          ${
            status.update_available && status.notes_url
              ? `<button class="btn" type="button" data-role="notes">查看更新详情</button>`
              : ""
          }
          <button class="btn primary" type="button" data-role="install" ${
            status.update_available && !installPreparing ? "" : "disabled"
          }>${installPreparing ? "正在准备安装包…" : "安装更新"}</button>
        </div>`;
}

// Windows 点「安装更新」后壳内可能先补下载；期间按钮保持禁用与提示文案。
function nativeInstallPlan(status) {
  const sparkle = status.install_engine === "sparkle";
  const size = status.pending_size ? `约 ${formatBytes(status.pending_size)}` : "安装包";
  const downloaded = !sparkle && status.prefetch_state === "done";
  const forceNow = mandatoryActive(status);
  const deadlineNote =
    !forceNow && status.mandatory && status.pending_deadline
      ? `该版本为强制更新，请在 ${status.pending_deadline} 前完成，到期后将无法跳过。`
      : "";
  // Sparkle 负责下载、验签、原子替换并自动重启；不再有「拖拽安装」这一步。
  const installTail = sparkle
    ? `安装时由 Sparkle 下载并校验${size}，完成后自动重启。是否继续？`
    : downloaded
      ? "将使用已下载并校验的安装包，随后关闭程序并完成安装。是否继续？"
      : `安装时会先下载并校验${size}，随后关闭程序并完成安装。是否继续？`;
  const message = forceNow
    ? `此更新已到截止时间（${mandatoryReasonText(status.reason) || "服务端要求"}），不能跳过。` +
      installTail
    : `将安装 ${versionWithBuild(
        status.pending_version,
        status.pending_build
      )}。` + deadlineNote + installTail;
  return { message, sparkle };
}

async function requestNativeInstall(status, nativeBridge, onPreparing) {
  const plan = nativeInstallPlan(status);
  const confirmed = await askConfirm(plan.message, { okText: "安装", cancelText: "取消" });
  if (!confirmed) return;
  if (!plan.sparkle) onPreparing();
  nativeBridge.xiaotuUpdateInstall.postMessage({});
}

function bindNativeCardControls(card, status, nativeBridge, onPreparing) {
  const checkButton = card.querySelector('[data-role="check"]');
  checkButton.addEventListener("click", () => {
    checkButton.disabled = true;
    checkButton.textContent = "检查中…";
    nativeBridge.xiaotuUpdateCheckNow.postMessage({});
  });
  const notesButton = card.querySelector('[data-role="notes"]');
  if (notesButton) {
    notesButton.addEventListener("click", () => openExternalUrl(status.notes_url));
  }
  const autoInput = card.querySelector('[data-role="auto-check"]');
  autoInput.addEventListener("change", () => {
    autoInput.disabled = true;
    nativeBridge.xiaotuUpdateOptions.postMessage({ auto_check: autoInput.checked });
  });
  card.querySelector('[data-role="install"]').addEventListener("click", () =>
    requestNativeInstall(status, nativeBridge, onPreparing)
  );
}

function normalizedStatusDone(payload, platform) {
  return normalizeUpdateStatus((payload && payload.status) || payload || {}, platform);
}

function normalizedEventStatus(payload, platform) {
  return normalizeUpdateStatus((payload && payload.status) || {}, platform);
}

function handleNativeCheckDone(payload, render, platform) {
  const status = normalizedEventStatus(payload, platform);
  render(status);
  if (payload && payload.update_available) {
    showNotice("发现新版本，可点「安装更新」完成替换", "ok");
  } else if (payload && payload.ok === false) {
    showNotice(nativeResultText(status), "error");
  } else {
    showNotice(nativeResultText(status), "ok");
  }
}

function handleNativeInstallDone(payload, nativeBridge, clearPreparing) {
  clearPreparing();
  if (payload && payload.ok === false) {
    showNotice(
      winInstallFailureText(
        payload.code,
        payload.detail,
        payload.status && payload.status.last_error
      ),
      "error"
    );
    // 补下载失败等场景：拉一次状态恢复按钮，让用户能直接重试。
    nativeBridge.xiaotuUpdateStatus.postMessage({});
  } else if (payload && (payload.code === "OPENED" || payload.code === "STARTED")) {
    showNotice("安装程序已启动，程序会自动关闭并完成安装", "ok");
  } else if (payload && payload.code === "MANUAL") {
    // 绿色版：壳已打开 zip 所在目录并退出，需用户手动解压覆盖。
    showNotice("更新包已下载并校验，已打开所在目录；关闭程序后解压覆盖原文件，重新打开即完成更新", "ok");
  }
}

function handleNativeOptionsDone(payload, render, platform) {
  if (payload && payload.ok === false) {
    showNotice("设置未保存：" + (payload.code || ""), "error");
  }
  render(normalizedEventStatus(payload, platform));
}

function handleNativeDownloadDone(payload, render, platform) {
  const status = normalizedEventStatus(payload, platform);
  render(status);
  if (payload && payload.ok === false) {
    showNotice(winFailureText(payload.code), "error");
  } else if (payload && payload.code === "STARTED") {
    showNotice("已开始下载，完成后会自动校验", "ok");
  }
}

function handleNativeCancelDone(payload, render, platform) {
  render(normalizedEventStatus(payload, platform));
  if (payload && payload.code === "CANCELED") {
    showNotice("已取消本次后台下载", "ok");
  }
}

function bindNativeUpdateCallbacks(render, platform, nativeBridge, clearPreparing) {
  window.xiaotuUpdateStatusDone = (payload) =>
    render(normalizedStatusDone(payload, platform));
  window.xiaotuUpdateCheckDone = (payload) => handleNativeCheckDone(payload, render, platform);
  window.xiaotuUpdateInstallDone = (payload) =>
    handleNativeInstallDone(payload, nativeBridge, clearPreparing);
  window.xiaotuUpdateOptionsDone = (payload) =>
    handleNativeOptionsDone(payload, render, platform);
  window.xiaotuUpdateDownloadDone = (payload) =>
    handleNativeDownloadDone(payload, render, platform);
  window.xiaotuUpdateCancelDone = (payload) =>
    handleNativeCancelDone(payload, render, platform);
}
