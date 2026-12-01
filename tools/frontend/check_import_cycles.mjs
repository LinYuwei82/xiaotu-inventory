#!/usr/bin/env node
// 前端 import 循环检查：零依赖，解析 web/app 下的静态 import/export ... from。
// 只处理相对路径；裸模块（node:*、第三方）忽略。
//
// 仓库当前存在存量循环，直接全量失败会挡住 CI。因此默认与基线文件
// tools/frontend/import-cycles-baseline.json 对照：只对“新增循环”报错；
// 用 --strict 可要求零循环，--update-baseline 可刷新基线（修复存量后使用）。

import { readdirSync, readFileSync, statSync, writeFileSync } from "node:fs";
import { join, relative, resolve, dirname } from "node:path";
import { fileURLToPath } from "node:url";

const repoRoot = resolve(dirname(fileURLToPath(import.meta.url)), "../..");
const appDir = join(repoRoot, "web/app");
const baselinePath = join(repoRoot, "tools/frontend/import-cycles-baseline.json");
const args = new Set(process.argv.slice(2));
const strict = args.has("--strict");
const updateBaseline = args.has("--update-baseline");

/** 递归收集 .js 文件 */
function collect(dir) {
  const out = [];
  for (const name of readdirSync(dir)) {
    const full = join(dir, name);
    if (statSync(full).isDirectory()) out.push(...collect(full));
    else if (name.endsWith(".js")) out.push(full);
  }
  return out;
}

/** 提取静态 import/export 的相对路径说明符 */
function specifiersOf(source) {
  const specs = [];
  const patterns = [
    /\bimport\s+(?:[\s\S]*?)\bfrom\s*["']([^"']+)["']/g,
    /\bimport\s*["']([^"']+)["']/g,
    /\bexport\s+(?:[\s\S]*?)\bfrom\s*["']([^"']+)["']/g,
  ];
  for (const re of patterns) {
    for (const m of source.matchAll(re)) specs.push(m[1]);
  }
  return specs;
}

/** 解析说明符为绝对路径；无法解析时返回 null */
function resolveSpecifier(fromFile, spec) {
  if (!spec.startsWith(".")) return null;
  const target = resolve(dirname(fromFile), spec);
  try {
    if (statSync(target).isFile()) return target;
  } catch {
    /* 继续尝试补扩展名 */
  }
  if (!target.endsWith(".js")) {
    try {
      if (statSync(`${target}.js`).isFile()) return `${target}.js`;
    } catch {
      /* 目录 index */
    }
    try {
      const idx = join(target, "index.js");
      if (statSync(idx).isFile()) return idx;
    } catch {
      /* 忽略 */
    }
  }
  return null;
}

const files = collect(appDir);
const graph = new Map(files.map((f) => [f, []]));
let edges = 0;

for (const file of files) {
  const source = readFileSync(file, "utf8");
  for (const spec of specifiersOf(source)) {
    const target = resolveSpecifier(file, spec);
    if (!target) continue;
    if (!graph.has(target)) graph.set(target, []);
    graph.get(file).push(target);
    edges += 1;
  }
}

const WHITE = 0;
const GRAY = 1;
const BLACK = 2;
const color = new Map(files.map((f) => [f, WHITE]));
const stack = [];
const cycles = [];

function dfs(node) {
  color.set(node, GRAY);
  stack.push(node);
  for (const next of graph.get(node) || []) {
    if (!color.has(next)) color.set(next, WHITE);
    if (color.get(next) === GRAY) {
      const start = stack.indexOf(next);
      cycles.push(stack.slice(start).concat(next));
    } else if (color.get(next) === WHITE) {
      dfs(next);
    }
  }
  stack.pop();
  color.set(node, BLACK);
}

for (const file of files) {
  if (color.get(file) === WHITE) dfs(file);
}

const rel = (p) => relative(repoRoot, p);
/** 把环规范化：从字典序最小的相对路径开始，便于与基线比较 */
function signature(cycle) {
  const items = cycle.slice(0, -1).map(rel);
  let best = 0;
  for (let i = 1; i < items.length; i += 1) {
    if (items[i] < items[best]) best = i;
  }
  const rotated = items.slice(best).concat(items.slice(0, best));
  return rotated.concat(rotated[0]).join(" -> ");
}

const signatures = [...new Set(cycles.map(signature))].sort();
console.log(`扫描 ${files.length} 个模块，${edges} 条静态依赖，发现 ${signatures.length} 个循环（去重）`);

if (updateBaseline) {
  writeFileSync(
    baselinePath,
    JSON.stringify(
      {
        note: "存量循环基线：修复后请用 node tools/frontend/check_import_cycles.mjs --update-baseline 刷新",
        cycles: signatures,
      },
      null,
      2
    ) + "\n"
  );
  console.log(`已写入基线：${rel(baselinePath)}`);
  process.exit(0);
}

if (strict) {
  for (const s of signatures) console.error("  " + s);
  process.exit(signatures.length === 0 ? 0 : 1);
}

let baseline = [];
try {
  baseline = JSON.parse(readFileSync(baselinePath, "utf8")).cycles || [];
} catch {
  console.log("未找到基线文件，按全量严格模式检查");
}

const known = new Set(baseline);
const added = signatures.filter((s) => !known.has(s));
const fixed = baseline.filter((s) => !signatures.includes(s));

if (fixed.length > 0) {
  console.log(`提示：${fixed.length} 个基线循环已消失，可用 --update-baseline 收紧基线`);
}
if (added.length === 0) {
  console.log(`未发现新增循环（存量基线 ${baseline.length} 个）`);
  process.exit(0);
}

console.error(`发现 ${added.length} 个新增循环依赖：`);
for (const s of added) console.error("  " + s);
process.exit(1);
