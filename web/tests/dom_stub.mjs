// 最小 DOM 桩：只覆盖 core_api 冒烟测试需要的接口，不引入 jsdom。
// 不是通用 DOM 实现；页面逻辑测试请勿复用。

function makeElement(tag = "div") {
  return {
    tagName: String(tag).toUpperCase(),
    id: "",
    className: "",
    textContent: "",
    innerHTML: "",
    hidden: false,
    value: "",
    checked: false,
    children: [],
    style: {},
    dataset: {},
    classList: {
      add() {},
      remove() {},
      toggle() {},
      contains() {
        return false;
      },
    },
    appendChild(child) {
      this.children.push(child);
      return child;
    },
    append() {},
    prepend() {},
    before() {},
    after() {},
    insertBefore(child) {
      return child;
    },
    replaceChildren() {},
    getAttribute() {
      return null;
    },
    hasAttribute() {
      return false;
    },
    remove() {},
    removeChild() {},
    setAttribute() {},
    removeAttribute() {},
    addEventListener() {},
    removeEventListener() {},
    querySelector() {
      return makeElement();
    },
    querySelectorAll() {
      return [];
    },
    closest() {
      return null;
    },
    focus() {},
    click() {},
    getContext() {
      return {};
    },
  };
}

export function installDomStub() {
  const byId = new Map();
  const body = makeElement("body");
  const documentStub = {
    body,
    documentElement: makeElement("html"),
    createElement: (tag) => makeElement(tag),
    getElementById: (id) => {
      if (!byId.has(id)) {
        const el = makeElement();
        el.id = id;
        byId.set(id, el);
      }
      return byId.get(id);
    },
    querySelector: () => makeElement(),
    querySelectorAll: () => [],
    addEventListener() {},
    removeEventListener() {},
  };

  const storage = new Map();
  const localStorageStub = {
    getItem: (k) => (storage.has(k) ? storage.get(k) : null),
    setItem: (k, v) => storage.set(k, String(v)),
    removeItem: (k) => storage.delete(k),
    clear: () => storage.clear(),
  };

  const windowStub = {
    XIAOTU_EDITION_CAPS: null,
    addEventListener() {},
    removeEventListener() {},
    localStorage: localStorageStub,
    location: { search: "", href: "http://127.0.0.1/", pathname: "/", hash: "" },
    setTimeout: globalThis.setTimeout,
    clearTimeout: globalThis.clearTimeout,
  };

  globalThis.window = windowStub;
  globalThis.document = documentStub;
  globalThis.localStorage = localStorageStub;
  globalThis.location = windowStub.location;
  // Node 20 没有全局 navigator（Node 21+ 才有且只读），按环境补齐。
  try {
    Object.defineProperty(globalThis, "navigator", {
      value: { onLine: true, userAgent: "node-smoke" },
      configurable: true,
      writable: true,
    });
  } catch {
    // 已有不可配置的 navigator：onLine 缺失时按在线处理即可。
  }

  return { document: documentStub, window: windowStub };
}
