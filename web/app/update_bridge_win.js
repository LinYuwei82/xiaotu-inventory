/* app/update_bridge_win.js：Windows WebView2 更新桥。
 * 由 update_bridge.js 拆出：HostObject updater_win 与 webview message 两条通道
 * 统一适配成 renderNativeUpdate 期望的形状。
 */
import { showNotice } from "./core_state.js";
import { isWinWebview } from "./core_export.js";
import {
  isWinCheckResult,
  isWinFailureCode,
  mapWinCheckResult,
  parseWebviewMessage,
} from "./update_normalize.js";
import { reportInstallResult } from "./update_install_result.js";

export let winUpdaterBridgeInstance = null;
export let winUpdaterListenerInstalled = false;
export let winUpdaterStatusCache = null;

// 壳内的 statusJson 不存最近一次检查结果，这里在 JS 侧记一份。
let lastCheckResult = "";

const DONE_CALLBACKS = {
  checkNow: "xiaotuUpdateCheckDone",
  downloadUpdate: "xiaotuUpdateDownloadDone",
  installUpdate: "xiaotuUpdateInstallDone",
  cancelPrefetch: "xiaotuUpdateCancelDone",
  setOptions: "xiaotuUpdateOptionsDone",
};

function finishWindowCallback(name, payload) {
  const fn = window[name];
  if (typeof fn === "function") fn(payload);
}

async function readStatus(updater) {
  const raw = await updater.statusJson();
  let parsed = {};
  try {
    parsed = JSON.parse(raw);
  } catch (error) {
    parsed = {};
  }
  if (!parsed.last_result && lastCheckResult) parsed.last_result = lastCheckResult;
  if (!lastCheckResult && isWinCheckResult(parsed.last_result)) {
    lastCheckResult = parsed.last_result;
  } else if (lastCheckResult) {
    parsed.last_result = lastCheckResult;
  }
  winUpdaterStatusCache = parsed;
  return parsed;
}

// 壳主动推送的启动快照：一次带上状态和上次安装结果（不依赖 HostObject 返回值）。
function handleStartup(msg, updater) {
  if (msg.status) {
    winUpdaterStatusCache = msg.status;
    finishWindowCallback("xiaotuUpdateStatusDone", {
      status: msg.status,
      code: "",
      ok: true,
      update_available: !!(msg.status.manifest_version || msg.status.version),
    });
  }
  if (msg.install_result && reportInstallResult(msg.install_result, winUpdaterStatusCache)) {
    try {
      updater.ackInstallResult();
    } catch (error) {
      // 旧壳没有该方法：下次启动会再提示。
    }
  }
}

function handleUpdaterEvent(msg) {
  if (msg.status) winUpdaterStatusCache = msg.status;
  // P3：win 桥不再预归一，透传引擎原始 status，由 handler 统一 normalize。
  const status = msg.status || winUpdaterStatusCache || {};
  const done = DONE_CALLBACKS[msg.event];
  if (!done) return;
  if (msg.event === "checkNow") {
    lastCheckResult = mapWinCheckResult(msg.code);
    status.last_result = lastCheckResult;
  } else if (lastCheckResult) {
    // 非检查事件（下载/安装/设置）的 status 里没有检查结果，
    // 用 JS 侧记下的一次补上，避免「检查结果」被打回「尚未检查」。
    status.last_result = lastCheckResult;
  }
  const failed = isWinFailureCode(msg.code);
  finishWindowCallback(done, {
    status,
    code: msg.code,
    // 壳的失败原因（如 RELAYUP_READONLY / RELAYUP_USER_FILES）随事件带回，
    // 前端映射成人话展示；缺省为空，渲染侧仍走原兜底链。
    detail: msg.detail || "",
    ok: !failed,
    update_available: !!(status.manifest_version || status.version),
  });
}

function handleWebviewMessage(event, updater) {
  const msg = parseWebviewMessage(event);
  if (!msg || !msg.event || msg.event === "printPdf") return;
  if (msg.event === "startup") {
    handleStartup(msg, updater);
    return;
  }
  handleUpdaterEvent(msg);
}

function installMessageListener(updater) {
  window.chrome.webview.addEventListener("message", (event) =>
    handleWebviewMessage(event, updater)
  );
}

// 状态回调优先让壳用事件推状态快照，避免依赖 HostObject 返回值。
function pushStatus(updater) {
  try {
    if (updater && typeof updater.reportStartup === "function") {
      updater.reportStartup();
      return;
    }
  } catch (error) {
    // 旧壳没有该方法：回退到返回值方式。
  }
  readStatus(updater)
    .then((status) => finishWindowCallback("xiaotuUpdateStatusDone", status))
    .catch(() => finishWindowCallback("xiaotuUpdateStatusDone", {}));
}

// 壳的 setOptions 需要两个参数，只是切换一项时用缓存里的另一项补齐。
function applyOptions(updater, opts) {
  const cache = winUpdaterStatusCache || {};
  const autoCheck =
    opts && "auto_check" in opts ? !!opts.auto_check : cache.auto_check !== false;
  const prefetch =
    opts && "prefetch" in opts ? !!opts.prefetch : cache.prefetch !== false;
  updater.setOptions(autoCheck, prefetch);
}

async function waitForPendingInstall(updater) {
  try {
    const status = winUpdaterStatusCache || (await readStatus(updater));
    if (status.pending_path) {
      updater.installUpdate();
      return;
    }
    // 还没下载：自动预取可能已经在跑，此时 downloadUpdate 只会回
    // ALREADY_RUNNING 且壳里 cb 为空、不产生任何完成事件，所以这里
    // 改为轮询状态——pending_path 一出现就安装，避免永久卡在
    // 「正在准备安装包…」。
    showNotice("正在下载安装包，完成后会自动开始安装", "ok");
    updater.downloadUpdate();
    pollPendingInstall(updater);
  } catch (error) {
    finishWindowCallback("xiaotuUpdateInstallDone", { ok: false, code: "BRIDGE_ERROR" });
  }
}

function pollPendingInstall(updater) {
  const deadline = Date.now() + 15 * 60 * 1000;
  let installing = false;
  const tick = async () => {
    if (installing) return;
    let latest = {};
    try {
      latest = await readStatus(updater);
    } catch (error) {
      latest = {};
    }
    if (latest.pending_path) {
      installing = true;
      updater.installUpdate();
      return;
    }
    if (latest.state === "FAILED" && latest.last_result === "DOWNLOAD_FAILED") {
      finishWindowCallback("xiaotuUpdateInstallDone", {
        status: latest,
        ok: false,
        code: "FAILED",
      });
      return;
    }
    if (Date.now() >= deadline) {
      finishWindowCallback("xiaotuUpdateInstallDone", {
        status: latest,
        ok: false,
        code: "DOWNLOAD_TIMEOUT",
      });
      return;
    }
    setTimeout(tick, 700);
  };
  setTimeout(tick, 700);
}

function createUpdaterFacade(updater) {
  return {
    xiaotuUpdateStatus: {
      postMessage: () => pushStatus(updater),
    },
    xiaotuUpdateCheckNow: {
      postMessage: () => {
        updater.checkNow();
      },
    },
    xiaotuUpdateOptions: {
      postMessage: (opts) => applyOptions(updater, opts),
    },
    xiaotuUpdateDownload: {
      postMessage: () => {
        updater.downloadUpdate();
      },
    },
    xiaotuUpdateCancelPrefetch: {
      postMessage: () => {
        updater.cancelPrefetch();
      },
    },
    xiaotuUpdateInstall: {
      postMessage: () => {
        waitForPendingInstall(updater);
      },
    },
  };
}

export function winUpdateBridge() {
  if (!isWinWebview()) return null;
  const hostObjects = window.chrome.webview.hostObjects;
  if (!hostObjects || !hostObjects.updater_win) return null;
  if (winUpdaterBridgeInstance) return winUpdaterBridgeInstance;

  const updater = hostObjects.updater_win;
  if (!winUpdaterListenerInstalled) {
    winUpdaterListenerInstalled = true;
    installMessageListener(updater);
  }
  winUpdaterBridgeInstance = createUpdaterFacade(updater);
  return winUpdaterBridgeInstance;
}
