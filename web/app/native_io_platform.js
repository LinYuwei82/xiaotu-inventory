/* app/native_io_platform.js：桌面壳 native_io 的平台探测（Windows WebView2 / macOS WKWebView）。
 * 由 native_io.js 拆出；只做宿主对象查找，不持有任何请求状态。
 */

export function currentWindow() {
  return typeof window === "undefined" ? null : window;
}

export function winWebview() {
  const w = currentWindow();
  if (!w || !w.chrome || !w.chrome.webview) return null;
  return w.chrome.webview;
}

export function winNativeIo() {
  const webview = winWebview();
  if (!webview || !webview.hostObjects) return null;
  return webview.hostObjects.native_io || null;
}

export function winSyncNativeIo() {
  const webview = winWebview();
  if (!webview || !webview.hostObjects || !webview.hostObjects.sync) return null;
  return webview.hostObjects.sync.native_io || null;
}

export function macHandler() {
  const w = currentWindow();
  if (!w || !w.webkit || !w.webkit.messageHandlers) return null;
  return w.webkit.messageHandlers.native_io || null;
}

export function detectPlatform() {
  try {
    if (winNativeIo()) {
      // 新壳有 submit（异步帧）；旧壳只有 saveFile/openFile，退回兼容通道。
      const sync = winSyncNativeIo();
      return sync && typeof sync.submit === "function" ? "windows" : "windows_legacy";
    }
    if (macHandler()) return "macos";
  } catch (error) {
    /* 某些旧 WebView 访问 hostObjects 会抛错，按不可用处理 */
  }
  return null;
}

export function isNativeIoBridgeAvailable() {
  return detectPlatform() !== null;
}
