/* app/update_bridge.js：桌面壳更新桥（macOS WKWebView / Windows WebView2）与强制升级拦截。
 * Windows 的具体协议适配见 update_bridge_win.js，安装结果提示见 update_install_result.js。
 */
import { askDialog } from "./core_dialog.js";
import { isWinWebview } from "./core_export.js";
import {
  formatBytes,
  mandatoryActive,
  mandatoryReasonText,
  normalizeUpdateStatus,
  versionWithBuild,
} from "./update_normalize.js";
import { winUpdateBridge } from "./update_bridge_win.js";

// macOS：WKWebView messageHandlers（方法名 xiaotuUpdateXxx，结果由原生调 window.xxxDone）。
export function nativeUpdateBridge() {
  if (window.webkit && window.webkit.messageHandlers) return window.webkit.messageHandlers;
  return winUpdateBridge();
}

// 壳状态归一的平台参数（mac v2 清单无构建号，pending_build 固定 0）。
export function nativeUpdatePlatform() {
  return window.webkit && window.webkit.messageHandlers ? "macos" : "windows";
}

// 强制升级拦截：壳内状态一到就弹不可跳过的提示，只能点「立即安装」。
// blocker 只弹一次；安装由壳交给 Sparkle 完成，安装包会重新下载。
export let mandatoryBlockOpen = false;
export function blockMandatoryUpdate(status) {
  if (mandatoryBlockOpen || !mandatoryActive(status)) return;
  const bridge = nativeUpdateBridge();
  if (!bridge || !bridge.xiaotuUpdateInstall) return;
  mandatoryBlockOpen = true;
  const reason = mandatoryReasonText(status.reason);
  const size = status.pending_size ? `约 ${formatBytes(status.pending_size)}` : "安装包";
  const deadline = status.pending_deadline
    ? `请于 ${status.pending_deadline} 前完成升级。`
    : "";
  askDialog({
    message:
      `当前版本必须升级${reason ? "（" + reason + "）" : ""}：` +
      `${versionWithBuild(status.pending_version, status.pending_build)}。` +
      `${deadline}安装时会重新下载${size}并退出程序，升级后才能继续使用。`,
    okText: "立即安装",
    cancelText: null,
    blocking: true,
  }).then(() => {
    bridge.xiaotuUpdateInstall.postMessage({});
    mandatoryBlockOpen = false;
  });
}

// 启动时主动取一次壳内更新状态，用于强制升级拦截；关于页打开后会自己再取。
export function requestNativeUpdateStatus(onStatus) {
  const bridge = nativeUpdateBridge();
  if (!bridge || !bridge.xiaotuUpdateStatus) return;
  const previous = window.xiaotuUpdateStatusDone;
  window.xiaotuUpdateStatusDone = (payload) => {
    window.xiaotuUpdateStatusDone = previous;
    const raw = payload && payload.status ? payload.status : payload;
    if (raw) {
      onStatus(normalizeUpdateStatus(raw, nativeUpdatePlatform()));
    }
  };
  bridge.xiaotuUpdateStatus.postMessage({});
}

// Windows 更新重启后的一次性结果提示：启动进入主界面后取一次。
export let installResultChecked = false;
export function maybeReportInstallResultOnce() {
  if (!isWinWebview() || installResultChecked) return;
  const hostObjects = window.chrome.webview.hostObjects;
  if (!hostObjects || !hostObjects.updater_win) return;
  installResultChecked = true;
  // 返回值型宿主调用在部分环境拿不到结果；改用 void 方法让壳用 startup 事件推送。
  try {
    hostObjects.updater_win.reportStartup();
  } catch (error) {
    // 旧壳没有该方法：静默跳过。
  }
}
