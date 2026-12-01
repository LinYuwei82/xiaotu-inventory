// @ts-check
// 前端最小 DOM 冒烟：验证 401 会触发登录渲染回调，正常响应不会。
// 运行：npm run test:web（node --test，无构建、无第三方依赖）

import test from "node:test";
import assert from "node:assert/strict";
import { installDomStub } from "./dom_stub.mjs";

installDomStub();

// 必须在 DOM 桩之后动态导入，模块顶层会读取 location/window/document。
const coreApi = await import("../app/core_api.js");
const { state } = await import("../app/core_state.js");

/** 构造最小 Response 替身，覆盖 core_api 用到的字段 */
function fakeResponse(status, body) {
  return {
    ok: status >= 200 && status < 300,
    status,
    headers: { get: () => "application/json" },
    json: async () => body,
    text: async () => JSON.stringify(body),
  };
}

test("401 响应触发登录渲染回调", async () => {
  const calls = [];
  coreApi.setUnauthorizedHandler((message) => calls.push(message));
  state.current = { id: 1, username: "tester" };

  const originalFetch = globalThis.fetch;
  globalThis.fetch = async () => fakeResponse(401, { message: "登录已过期" });
  try {
    await assert.rejects(() => coreApi.api("GET", "/api/items"), /登录已过期/);
  } finally {
    globalThis.fetch = originalFetch;
  }

  assert.deepEqual(calls, ["登录已过期，请重新登录"]);
});

test("正常响应不触发登录渲染回调", async () => {
  const calls = [];
  coreApi.setUnauthorizedHandler((message) => calls.push(message));
  state.current = { id: 1, username: "tester" };

  const originalFetch = globalThis.fetch;
  globalThis.fetch = async () => fakeResponse(200, { items: [], total: 0 });
  try {
    const result = await coreApi.api("GET", "/api/items");
    assert.deepEqual(result, { items: [], total: 0 });
  } finally {
    globalThis.fetch = originalFetch;
  }

  assert.deepEqual(calls, []);
});
