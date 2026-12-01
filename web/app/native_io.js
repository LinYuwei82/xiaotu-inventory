/* app/native_io.js：桌面壳 native_io 异步 IPC 的前端 Promise 封装。
 *
 * 设计：
 *   - 每次调用生成唯一 request_id，原生结果帧必须带回同一个 ID；
 *   - 两个平台共用同一套 Promise/取消/错误码逻辑：
 *       Windows WebView2：hostObjects.native_io.submit(requestId, op, payloadJson)
 *       macOS WKWebView ：webkit.messageHandlers.native_io.postMessage({request_id,...})
 *     结果统一从 nativeIoResult 帧进入 handleFrame；
 *   - 支持 AbortSignal 与可选超时：前端先 reject 并停止等待，再通知原生作废；
 *   - openUrl 属于触发型内存操作，保持同步通道，不包 Promise。
 */

export class NativeIoError extends Error {
  constructor(code, message, detail) {
    super(message || "原生文件操作失败");
    this.name = "NativeIoError";
    this.code = code || "internal_error";
    this.detail = detail || null;
  }
}

const CODE_MESSAGES = {
  bridge_unavailable: "当前环境没有原生文件桥",
  invalid_request: "原生文件请求参数不合法",
  unknown_op: "未知的原生文件操作",
  read_failed: "读取文件失败",
  write_failed: "写入文件失败",
  decode_failed: "文件内容不是合法的 base64",
  encode_failed: "base64 编码失败",
  file_too_large: "文件超过 100MB 上限",
  open_url_failed: "打开链接失败",
  timeout: "原生文件操作超时",
  internal_error: "原生文件操作失败",
};

let installed = false;
let requestSeq = 0;
let requestPrefix = "";
const pending = new Map();

function currentWindow() {
  return typeof window === "undefined" ? null : window;
}

function winWebview() {
  const w = currentWindow();
  if (!w || !w.chrome || !w.chrome.webview) return null;
  return w.chrome.webview;
}

function winNativeIo() {
  const webview = winWebview();
  if (!webview || !webview.hostObjects) return null;
  return webview.hostObjects.native_io || null;
}

function winSyncNativeIo() {
  const webview = winWebview();
  if (!webview || !webview.hostObjects || !webview.hostObjects.sync) return null;
  return webview.hostObjects.sync.native_io || null;
}

function macHandler() {
  const w = currentWindow();
  if (!w || !w.webkit || !w.webkit.messageHandlers) return null;
  return w.webkit.messageHandlers.native_io || null;
}

function detectPlatform() {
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

function nextRequestId() {
  requestSeq += 1;
  if (!requestPrefix) {
    requestPrefix =
      "nio-" + Date.now().toString(36) + "-" + Math.random().toString(36).slice(2, 8);
  }
  return requestPrefix + "-" + requestSeq;
}

function normalizeFrame(data) {
  if (typeof data === "string") {
    try {
      return JSON.parse(data);
    } catch (error) {
      return null;
    }
  }
  return data && typeof data === "object" ? data : null;
}

function abortError() {
  const error = new Error("操作已取消");
  error.name = "AbortError";
  error.code = "aborted";
  return error;
}

function install() {
  if (installed) return;
  installed = true;
  const webview = winWebview();
  if (webview && typeof webview.addEventListener === "function") {
    webview.addEventListener("message", (event) => handleFrame(normalizeFrame(event.data)));
  }
  const w = currentWindow();
  if (w && macHandler()) {
    // 原生侧用 evaluateJavaScript 调这个函数；必须挂成全局。
    w.__xiaotuNativeIoResult = (frame) => handleFrame(normalizeFrame(frame));
  }
}

function settle(item) {
  pending.delete(item.id);
  if (item.timer !== null) {
    clearTimeout(item.timer);
    item.timer = null;
  }
  if (item.signal && item.onAbort) {
    item.signal.removeEventListener("abort", item.onAbort);
    item.onAbort = null;
  }
}

function frameError(frame) {
  const code = frame.code || "internal_error";
  return new NativeIoError(code, frame.message || CODE_MESSAGES[code] || CODE_MESSAGES.internal_error, frame);
}

function handleFrame(frame) {
  if (!frame || frame.event !== "nativeIoResult") return;
  const item = pending.get(frame.request_id);
  if (!item) return;  // 超时 / 取消后的迟到结果：直接丢弃，不再打扰前端
  settle(item);

  if (frame.status === "ok") {
    item.resolve(frame.payload || {});
    return;
  }
  if (frame.status === "canceled") {
    // 用户在原生对话框点了取消：不是错误，沿用旧语义返回 null / false。
    item.resolve(item.op === "saveFile" ? false : null);
    return;
  }
  if (frame.code === "canceled") {
    item.reject(abortError());
    return;
  }
  item.reject(frameError(frame));
}

function failPending(id, error) {
  const item = pending.get(id);
  if (!item) return;
  settle(item);
  item.reject(error);
}

function resolvePending(id, value) {
  const item = pending.get(id);
  if (!item) return;
  settle(item);
  item.resolve(value);
}

// 旧版 Windows 壳只有 saveFile/openFile（同步阻塞实现）。新前端降级到这里时
// 仍保持相同的外部 Promise 语义；旧壳没有 cancel/request_id，取消只停止前端等待。
function sendLegacyRequest(requestId, op, payload) {
  const proxy = winNativeIo();
  Promise.resolve(proxy)
    .then(async (io) => {
      if (!io) throw new Error("native_io 不可用");
      if (op === "openFile") {
        const raw = await io.openFile(payload.filter_name, payload.filter_spec);
        const result = typeof raw === "string" ? JSON.parse(raw) : raw;
        if (!result || !result.ok) return null;
        return {
          name: String(result.name || ""),
          base64: String(result.base64 || ""),
          size: Number(result.size) || 0,
        };
      }
      if (op === "saveFile") {
        const ok = await io.saveFile(payload.filename, payload.base64);
        return ok !== false;
      }
      throw new Error("未知的 native_io 操作");
    })
    .then((value) => resolvePending(requestId, value))
    .catch((error) => {
      failPending(
        requestId,
        new NativeIoError("internal_error", error && error.message ? error.message : CODE_MESSAGES.internal_error)
      );
    });
}

function cancelNative(requestId) {
  const webview = winWebview();
  if (webview) {
    try {
      const sync = webview.hostObjects && webview.hostObjects.sync;
      if (sync && sync.native_io && typeof sync.native_io.cancel === "function") {
        sync.native_io.cancel(requestId);
        return;
      }
    } catch (error) {
      /* 没有 sync 代理时回落到异步代理 */
    }
    try {
      Promise.resolve(webview.hostObjects.native_io)
        .then((io) => io && typeof io.cancel === "function" && io.cancel(requestId))
        .catch(() => {});
    } catch (error) {
      /* 壳正在退出：忽略 */
    }
    return;
  }
  const handler = macHandler();
  if (handler) {
    try {
      const ack = handler.postMessage({ kind: "cancel", request_id: requestId });
      if (ack && typeof ack.catch === "function") ack.catch(() => {});
    } catch (error) {
      /* 壳正在退出：忽略 */
    }
  }
}

function sendRequest(platform, requestId, op, payload) {
  if (platform === "windows_legacy") {
    sendLegacyRequest(requestId, op, payload);
    return;
  }
  if (platform === "windows") {
    const proxy = winNativeIo();
    Promise.resolve(proxy)
      .then((io) => {
        if (!io || typeof io.submit !== "function") {
          throw new Error("native_io.submit 不可用");
        }
        return io.submit(requestId, op, JSON.stringify(payload));
      })
      .then((accepted) => {
        if (accepted === false) {
          failPending(
            requestId,
            new NativeIoError("invalid_request", CODE_MESSAGES.invalid_request)
          );
        }
      })
      .catch((error) => {
        failPending(
          requestId,
          new NativeIoError("internal_error", error && error.message ? error.message : CODE_MESSAGES.internal_error)
        );
      });
    return;
  }

  const handler = macHandler();
  const ack = handler.postMessage({ kind: "request", request_id: requestId, op, payload });
  if (ack && typeof ack.then === "function") {
    ack
      .then((reply) => {
        if (reply && reply.ok === false) {
          failPending(
            requestId,
            new NativeIoError(reply.error || "invalid_request", CODE_MESSAGES.invalid_request)
          );
        }
      })
      .catch((error) => {
        failPending(
          requestId,
          new NativeIoError("internal_error", error && error.message ? error.message : CODE_MESSAGES.internal_error)
        );
      });
  }
}

function request(op, payload, options) {
  install();
  const platform = detectPlatform();
  if (!platform) {
    return Promise.reject(
      new NativeIoError("bridge_unavailable", CODE_MESSAGES.bridge_unavailable)
    );
  }

  const requestId = nextRequestId();
  return new Promise((resolve, reject) => {
    const item = {
      id: requestId,
      op,
      resolve,
      reject,
      timer: null,
      signal: options && options.signal ? options.signal : null,
      onAbort: null,
    };
    pending.set(requestId, item);

    if (item.signal) {
      if (item.signal.aborted) {
        settle(item);
        reject(abortError());
        cancelNative(requestId);
        return;
      }
      item.onAbort = () => {
        if (!pending.has(requestId)) return;
        settle(item);
        reject(abortError());
        cancelNative(requestId);
      };
      item.signal.addEventListener("abort", item.onAbort, { once: true });
    }

    const timeoutMs = Number(options && options.timeoutMs) || 0;
    if (timeoutMs > 0) {
      item.timer = setTimeout(() => {
        if (!pending.has(requestId)) return;
        settle(item);
        reject(new NativeIoError("timeout", CODE_MESSAGES.timeout));
        cancelNative(requestId);
      }, timeoutMs);
    }

    try {
      sendRequest(platform, requestId, op, payload);
    } catch (error) {
      settle(item);
      reject(
        new NativeIoError("internal_error", error && error.message ? error.message : CODE_MESSAGES.internal_error)
      );
    }
  });
}

/** 打开文件。用户取消时 resolve(null)；失败时 reject(NativeIoError)。 */
export function openFile(filterName, filterSpec, options = {}) {
  return request(
    "openFile",
    { filter_name: String(filterName || ""), filter_spec: String(filterSpec || "") },
    options
  ).then((payload) => {
    if (!payload || typeof payload !== "object") return null;
    return {
      name: String(payload.name || ""),
      base64: String(payload.base64 || ""),
      size: Number(payload.size) || 0,
    };
  });
}

/** 保存 base64 内容。成功 resolve(true)，用户取消 resolve(false)，失败 reject。 */
export function saveFile(filename, base64, options = {}) {
  return request(
    "saveFile",
    { filename: String(filename || ""), base64: String(base64 || "") },
    options
  ).then((result) => result !== false);
}

/** 保存文本（UTF-8，不加 BOM；需要 BOM 的调用方自行拼在 text 里）。 */
export function saveTextFile(filename, text, options = {}) {
  return saveFile(filename, textToBase64(text), options);
}

/** 用系统默认浏览器打开外链：触发型同步通道，不返回 Promise。 */
export function openUrl(url) {
  if (!url) return false;
  const webview = winWebview();
  if (webview) {
    try {
      const sync = webview.hostObjects && webview.hostObjects.sync;
      if (sync && sync.native_io && typeof sync.native_io.openUrl === "function") {
        return !!sync.native_io.openUrl(url);
      }
    } catch (error) {
      /* 没有 sync 代理时回落到异步代理 */
    }
    try {
      Promise.resolve(webview.hostObjects.native_io)
        .then((io) => io && typeof io.openUrl === "function" && io.openUrl(url))
        .catch(() => {});
      return true;
    } catch (error) {
      return false;
    }
  }
  const handler = macHandler();
  if (handler) {
    try {
      const ack = handler.postMessage({ kind: "openUrl", url });
      if (ack && typeof ack.catch === "function") ack.catch(() => {});
      return true;
    } catch (error) {
      return false;
    }
  }
  return false;
}

export function base64ToBytes(base64) {
  const binary = atob(base64 || "");
  const bytes = new Uint8Array(binary.length);
  for (let i = 0; i < binary.length; i += 1) bytes[i] = binary.charCodeAt(i);
  return bytes;
}

function bytesToBase64(bytes) {
  let binary = "";
  const chunk = 0x8000;
  for (let i = 0; i < bytes.length; i += chunk) {
    binary += String.fromCharCode.apply(null, bytes.subarray(i, i + chunk));
  }
  return btoa(binary);
}

function textToBase64(text) {
  return bytesToBase64(new TextEncoder().encode(String(text == null ? "" : text)));
}
