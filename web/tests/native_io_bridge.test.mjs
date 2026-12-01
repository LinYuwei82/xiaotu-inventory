// web/app/native_io.js 的 Promise 封装回归：request_id 匹配、乱序结果、
// 用户取消、AbortSignal、超时、错误码透传，以及 Windows / macOS 两条传输路径。

import test from "node:test";
import assert from "node:assert/strict";

let importSeq = 0;
async function loadBridge() {
  importSeq += 1;
  return import(`../app/native_io.js?case=${importSeq}`);
}

function tick() {
  return new Promise((resolve) => setTimeout(resolve, 0));
}

function installWinMock() {
  const calls = [];
  const listeners = [];
  const io = {
    submit(id, op, payload) {
      calls.push({ type: "submit", id, op, payload });
      return Promise.resolve(true);
    },
    cancel(id) {
      calls.push({ type: "cancel", id });
      return Promise.resolve(true);
    },
    openUrl(url) {
      calls.push({ type: "openUrl", url });
      return true;
    },
  };
  globalThis.window = {
    chrome: {
      webview: {
        hostObjects: { native_io: io, sync: { native_io: io } },
        addEventListener(name, handler) {
          listeners.push(handler);
        },
      },
    },
  };
  return {
    calls,
    emit(frame) {
      for (const handler of listeners) handler({ data: frame });
    },
  };
}

function installWinLegacyMock() {
  const calls = [];
  const io = {
    openFile(name, spec) {
      calls.push({ type: "openFile", name, spec });
      return JSON.stringify({ ok: true, name: "legacy.xlsx", base64: "AQI=", size: 2 });
    },
    saveFile(filename, base64) {
      calls.push({ type: "saveFile", filename, base64 });
      return true;
    },
    openUrl(url) {
      calls.push({ type: "openUrl", url });
      return true;
    },
  };
  globalThis.window = {
    chrome: {
      webview: {
        hostObjects: { native_io: io, sync: { native_io: io } },
        addEventListener() {},
      },
    },
  };
  return { calls };
}

function installMacMock() {
  const posted = [];
  const handler = {
    postMessage(message) {
      posted.push(message);
      return Promise.resolve({ ok: true });
    },
  };
  globalThis.window = { webkit: { messageHandlers: { native_io: handler } } };
  return {
    posted,
    emit(frame) {
      return globalThis.window.__xiaotuNativeIoResult(frame);
    },
  };
}

function cleanup() {
  delete globalThis.window;
}

test("Windows：openFile 按 request_id 回推结果并解析 payload", async () => {
  const mock = installWinMock();
  try {
    const bridge = await loadBridge();
    const promise = bridge.openFile("Excel 文件", "*.xlsx");
    await tick();
    assert.equal(mock.calls.length, 1);
    const call = mock.calls[0];
    assert.equal(call.type, "submit");
    assert.equal(call.op, "openFile");
    assert.deepEqual(JSON.parse(call.payload), {
      filter_name: "Excel 文件",
      filter_spec: "*.xlsx",
    });

    mock.emit({
      event: "nativeIoResult",
      request_id: call.id,
      op: "openFile",
      status: "ok",
      code: "ok",
      payload: { name: "a.xlsx", base64: "AQI=", size: 2 },
    });
    assert.deepEqual(await promise, { name: "a.xlsx", base64: "AQI=", size: 2 });
  } finally {
    cleanup();
  }
});

test("Windows：结果乱序到达时仍按 request_id 匹配各自 Promise", async () => {
  const mock = installWinMock();
  try {
    const bridge = await loadBridge();
    const first = bridge.openFile("Excel", "*.xlsx");
    const second = bridge.saveFile("b.csv", "AQI=");
    await tick();
    assert.equal(mock.calls.length, 2);
    const [openCall, saveCall] = mock.calls;

    mock.emit({
      event: "nativeIoResult",
      request_id: saveCall.id,
      op: "saveFile",
      status: "ok",
      code: "ok",
      payload: { bytes: 2 },
    });
    assert.equal(await second, true);
    mock.emit({
      event: "nativeIoResult",
      request_id: openCall.id,
      op: "openFile",
      status: "ok",
      code: "ok",
      payload: { name: "a.xlsx", base64: "", size: 0 },
    });
    assert.deepEqual(await first, { name: "a.xlsx", base64: "", size: 0 });
  } finally {
    cleanup();
  }
});

test("错误帧保留原生错误码并 reject NativeIoError", async () => {
  const mock = installWinMock();
  try {
    const bridge = await loadBridge();
    const promise = bridge.openFile("Excel", "*.xlsx");
    await tick();
    mock.emit({
      event: "nativeIoResult",
      request_id: mock.calls[0].id,
      op: "openFile",
      status: "error",
      code: "read_failed",
      message: "读取文件失败",
    });
    await assert.rejects(promise, (error) => {
      assert.equal(error.name, "NativeIoError");
      assert.equal(error.code, "read_failed");
      assert.equal(error.message, "读取文件失败");
      return true;
    });
  } finally {
    cleanup();
  }
});

test("用户在原生对话框取消：openFile 返回 null，saveFile 返回 false", async () => {
  const mock = installWinMock();
  try {
    const bridge = await loadBridge();
    const open = bridge.openFile("Excel", "*.xlsx");
    await tick();
    mock.emit({
      event: "nativeIoResult",
      request_id: mock.calls[0].id,
      op: "openFile",
      status: "canceled",
      code: "user_cancel",
    });
    assert.equal(await open, null);

    const save = bridge.saveFile("a.csv", "AQI=");
    await tick();
    mock.emit({
      event: "nativeIoResult",
      request_id: mock.calls[1].id,
      op: "saveFile",
      status: "canceled",
      code: "user_cancel",
    });
    assert.equal(await save, false);
  } finally {
    cleanup();
  }
});

test("AbortSignal：立即 reject 并通知原生 cancel，迟到结果被忽略", async () => {
  const mock = installWinMock();
  try {
    const bridge = await loadBridge();
    const controller = new AbortController();
    const promise = bridge.openFile("Excel", "*.xlsx", { signal: controller.signal });
    await tick();
    const requestId = mock.calls[0].id;
    controller.abort();
    await assert.rejects(promise, (error) => error.name === "AbortError");
    assert.ok(mock.calls.some((call) => call.type === "cancel" && call.id === requestId));

    // 原生工作线程可能仍在跑；迟到结果不得再次改变 Promise 状态。
    mock.emit({
      event: "nativeIoResult",
      request_id: requestId,
      op: "openFile",
      status: "ok",
      code: "ok",
      payload: { name: "late.xlsx", base64: "", size: 0 },
    });
  } finally {
    cleanup();
  }
});

test("超时：按 timeoutMs reject timeout 并发送 cancel", async () => {
  const mock = installWinMock();
  try {
    const bridge = await loadBridge();
    const promise = bridge.saveFile("a.csv", "AQI=", { timeoutMs: 10 });
    await tick();
    const requestId = mock.calls[0].id;
    await assert.rejects(promise, (error) => {
      assert.equal(error.name, "NativeIoError");
      assert.equal(error.code, "timeout");
      return true;
    });
    assert.ok(mock.calls.some((call) => call.type === "cancel" && call.id === requestId));
  } finally {
    cleanup();
  }
});

test("旧版 Windows 壳（只有 saveFile/openFile）自动降级到兼容通道", async () => {
  const mock = installWinLegacyMock();
  try {
    const bridge = await loadBridge();
    assert.equal(bridge.isNativeIoBridgeAvailable(), true);
    assert.deepEqual(await bridge.openFile("Excel", "*.xlsx"), {
      name: "legacy.xlsx",
      base64: "AQI=",
      size: 2,
    });
    assert.equal(await bridge.saveFile("a.csv", "AQI="), true);
    assert.equal(mock.calls[0].type, "openFile");
    assert.equal(mock.calls[1].type, "saveFile");
  } finally {
    cleanup();
  }
});

test("macOS：WithReply 通道发起请求，__xiaotuNativeIoResult 回推结果", async () => {
  const mock = installMacMock();
  try {
    const bridge = await loadBridge();
    const promise = bridge.openFile("Excel", "*.xlsx");
    await tick();
    assert.equal(mock.posted.length, 1);
    assert.equal(mock.posted[0].kind, "request");
    assert.equal(mock.posted[0].op, "openFile");
    mock.emit({
      event: "nativeIoResult",
      request_id: mock.posted[0].request_id,
      op: "openFile",
      status: "ok",
      code: "ok",
      payload: { name: "m.xlsx", base64: "AQI=", size: 2 },
    });
    assert.deepEqual(await promise, { name: "m.xlsx", base64: "AQI=", size: 2 });
  } finally {
    cleanup();
  }
});

test("openUrl 走同步触发通道，不创建 Promise", async () => {
  const mock = installWinMock();
  try {
    const bridge = await loadBridge();
    assert.equal(bridge.openUrl("https://example.com/release"), true);
    assert.equal(mock.calls[0].type, "openUrl");
    assert.equal(mock.calls[0].url, "https://example.com/release");
  } finally {
    cleanup();
  }
});
