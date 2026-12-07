/* app/core_api_transport.js：请求选项构造、单次 fetch（统一超时）与 HTTP 错误处理。
 * 由 core_api.js 拆出；重试与 401 回调仍由 core_api 的 apiRequest 编排。
 */
import { EDITION_CAPS, state } from "./core_state.js";
import { flushActiveDraft, stopDraftTimer } from "./core_draft.js";

export function buildRequestOptions(method, body) {
  const options = /** @type {RequestInit & {headers: Record<string, string>}} */ ({
    method,
    credentials: "include",
    headers: {},
  });
  if (EDITION_CAPS) {
    options.headers["X-API-Version"] = String(EDITION_CAPS.api_version);
  }
  if (state.csrf && method !== "GET") {
    options.headers["X-CSRF-Token"] = state.csrf;
  }
  if (body !== undefined) {
    options.headers["Content-Type"] = "application/json";
    options.body = JSON.stringify(body);
  }
  return options;
}

/**
 * 单次请求：统一超时并按 JSON 解析响应；网络/超时失败通过 failure 返回，不抛出。
 * @param {string} url
 * @param {RequestInit & {headers: Record<string, string>}} options
 * @param {number} timeoutMs
 */
export async function fetchJson(url, options, timeoutMs) {
  const controller = typeof AbortController === "function" ? new AbortController() : null;
  const timer = controller ? setTimeout(() => controller.abort(), timeoutMs) : 0;
  let response = null;
  let payload = null;
  let failure = null;
  try {
    response = await fetch(
      url,
      controller ? { ...options, signal: controller.signal } : options
    );
    try {
      payload = await response.json();
    } catch (error) {
      payload = null;
    }
  } catch (error) {
    failure = error;
  } finally {
    if (timer) clearTimeout(timer);
  }
  return { response, payload, failure };
}

// 4xx/5xx：401 先落草稿并通知登录页，再把 HTTP 状态与业务错误码挂在 Error 上。
export function throwHttpError(response, payload, method, path, onUnauthorized) {
  if (
    response.status === 401 &&
    state.current &&
    path !== "/api/login" &&
    path !== "/api/session"
  ) {
    flushActiveDraft();
    stopDraftTimer();
    if (onUnauthorized) onUnauthorized("登录已过期，请重新登录");
  }
  const message = payload && payload.message ? payload.message : "HTTP " + response.status;
  const error = new Error(message);
  error.status = response.status;
  error.code = payload && payload.code;
  throw error;
}
