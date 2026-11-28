// 前端纯逻辑回归：金额/数量定点换算、格式化文案，以及 pages.json 路由快照。
// 这些模块是浏览器 ES Module（仓库无 package.json），用去掉 `export` 后在
// Function 里求值的方式加载，测的仍是生产源码本体。
// 运行：node --test tests/web_core_format_test.mjs

import test from "node:test";
import assert from "node:assert/strict";
import { existsSync, readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";

const repoRoot = join(dirname(fileURLToPath(import.meta.url)), "..");

function loadModule(relativePath) {
  const source = readFileSync(join(repoRoot, relativePath), "utf8").replace(/^\s*export\s+/gm, "");
  // 去掉 export 后顶层声明回到行首；函数内部的 const 仍有缩进，不会被误收。
  const names = [...source.matchAll(/^(?:function|const)\s+([A-Za-z_$][\w$]*)/gm)].map(
    (match) => match[1]
  );
  return new Function(`${source}\nreturn {${names.join(",")}};`)();
}

const fmt = loadModule("web/app/core_format.js");
const update = loadModule("web/app/update_normalize.js");

test("escapeHtml 转义五个特殊字符并兜底空值", () => {
  assert.equal(fmt.escapeHtml(`<a href="x">&'`), "&lt;a href=&quot;x&quot;&gt;&amp;&#39;");
  assert.equal(fmt.escapeHtml(null), "");
  assert.equal(fmt.escapeHtml(undefined), "");
  assert.equal(fmt.escapeHtml(0), "0");
});

test("itemOptionText 用编码 名称 规格拼接，缺规格不留空格", () => {
  assert.equal(fmt.itemOptionText({ code: "A01", name: "螺丝", spec: "M3" }), "A01 螺丝 M3");
  assert.equal(fmt.itemOptionText({ code: "A01", name: "螺丝", spec: "" }), "A01 螺丝");
  assert.equal(fmt.itemOptionText({ code: "A01", name: "螺丝" }), "A01 螺丝");
  assert.equal(fmt.itemOptionText(null), "");
});

test("money 按分转两位小数", () => {
  assert.equal(fmt.money(0), "0.00");
  assert.equal(fmt.money(1234), "12.34");
  assert.equal(fmt.money(-5), "-0.05");
  assert.equal(fmt.money(undefined), "0.00");
});

test("qtyText 区分服务端十进制字符串与本地定点整数", () => {
  assert.equal(fmt.qtyText("1.25"), "1.25");  // 字符串原样返回
  assert.equal(fmt.qtyText(0n), "0");
  assert.equal(fmt.qtyText(10000n), "1");
  assert.equal(fmt.qtyText(12500n), "1.25");
  assert.equal(fmt.qtyText(10001n), "1.0001");
  assert.equal(fmt.qtyText(-12500n), "-1.25");
  assert.equal(fmt.qtyText(null), "");
  assert.equal(fmt.qtyText(""), "");
});

test("parseQty 校验小数位、负数、零与整数位上限", () => {
  assert.equal(fmt.parseQty("1.25", false), "12500");
  assert.equal(fmt.parseQty(" 003 ", false), "30000");
  assert.equal(fmt.parseQty("0", true), "0");
  assert.equal(fmt.parseQty("0", false), null);
  assert.equal(fmt.parseQty("-1", true), null);
  assert.equal(fmt.parseQty("1.23456", true), null);
  assert.equal(fmt.parseQty("1234567890", true), null);  // 整数位超过 9
  assert.equal(fmt.parseQty("abc", true), null);
  assert.equal(fmt.parseQty("", true), null);
});

test("qtyAmountText / qtyAmountCents 与后端同一四舍五入口径", () => {
  assert.equal(fmt.qtyAmountText(null, 100), "—");
  assert.equal(fmt.qtyAmountText(10000n, 199), "1.99");
  assert.equal(fmt.qtyAmountText(5000n, 199), "1.00");   // 0.995 分向上舍入
  assert.equal(fmt.qtyAmountText(-5000n, 199), "-1.00"); // 负数对称舍入
  assert.equal(fmt.qtyAmountCents(10000n, 199), 199);
  assert.equal(fmt.qtyAmountCents(5000n, 199), 100);
  assert.equal(fmt.qtyAmountCents(null, 199), 0);
});

test("taxForAmount 价内价外税额均逐行四舍五入", () => {
  assert.deepEqual(fmt.taxForAmount(10000, 0, false), { net: 10000, tax: 0 });
  assert.deepEqual(fmt.taxForAmount(10000, 1300, false), { net: 10000, tax: 1300 });
  assert.deepEqual(fmt.taxForAmount(11300, 1300, true), { net: 10000, tax: 1300 });
  // 单行 1 分、13%：税额 0 分，净额不变，保证净额 + 税额 = 价税合计。
  assert.deepEqual(fmt.taxForAmount(1, 1300, true), { net: 1, tax: 0 });
});

test("数量符号与业务枚举文案", () => {
  assert.equal(fmt.qtyIsNegative("-1"), true);
  assert.equal(fmt.qtyIsNegative("1"), false);
  assert.equal(fmt.qtyIsNegative(null), false);
  assert.equal(fmt.bizCategoryText("GIFT"), "赠品");
  assert.equal(fmt.bizCategoryText("OPENING"), "期初");
  assert.equal(fmt.bizCategoryText("UNKNOWN"), "");
  assert.equal(fmt.bizTypeText("PUR_IN"), "采购入库");
  assert.equal(fmt.bizTypeText("REVERSE"), "反审核回冲");
  assert.equal(fmt.bizTypeText("SAL_OUT_REVERSE"), "销售出库回冲");
  assert.equal(fmt.bizTypeText("CST_ADJ"), "成本调整");
  assert.equal(fmt.bizTypeText("CUSTOM"), "CUSTOM");  // 未知码原样回显
});

test("更新辅助：字节格式化与版本号文案", () => {
  assert.equal(update.formatBytes(0), "0 B");
  assert.equal(update.formatBytes(1024), "1.0 KB");
  assert.equal(update.formatBytes(1024 * 1024), "1.0 MB");
  assert.equal(update.formatBytes(1024 * 1024 * 1024), "1.00 GB");
  assert.equal(update.versionWithBuild("1.4.3", 0), "1.4.3");
  assert.equal(update.versionWithBuild("1.4.3", 2026111801), "1.4.3（构建 2026111801）");
  assert.equal(update.versionWithBuild("", 0), "新版本");
});

test("pages.json 路由快照：键、权限与脚本文件一致", () => {
  const pages = JSON.parse(readFileSync(join(repoRoot, "web", "gen", "pages.json"), "utf8"));
  // 快照：新增或调整主数据路由时必须同步更新这里，避免前端菜单悄悄漂移。
  assert.deepEqual(
    pages.map((page) => page.key),
    ["item", "unit", "warehouse", "customer", "supplier", "employee", "fund_account"]
  );
  const keys = new Set();
  const scripts = new Set();
  for (const page of pages) {
    assert.equal(typeof page.title, "string");
    assert.ok(page.title.length > 0, `${page.key} 缺少标题`);
    assert.ok(page.permission.endsWith(".read"), `${page.key} 权限应为 *.read`);
    assert.ok(page.script.startsWith("/gen/"), `${page.key} 脚本应位于 /gen/`);
    assert.ok(!keys.has(page.key), `重复路由键 ${page.key}`);
    assert.ok(!scripts.has(page.script), `重复脚本 ${page.script}`);
    keys.add(page.key);
    scripts.add(page.script);
    assert.ok(existsSync(join(repoRoot, "web", page.script.slice(1))), `${page.script} 不存在`);
  }
});
