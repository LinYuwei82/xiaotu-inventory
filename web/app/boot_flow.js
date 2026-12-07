/* app/boot_flow.js：启动流程编排：登录门禁、首屏引导与页面脚本加载。
 * 由 boot.js 拆出；入口只负责全局事件与触发一次 bootstrap。
 */
import { api, loadScript } from "./core_api.js";
import { API_BASE, showNotice, state } from "./core_state.js";
import { blockMandatoryUpdate, maybeReportInstallResultOnce, requestNativeUpdateStatus } from "./update_bridge.js";
import { applyHealthState, applySessionMe, resolveSession, showDataDirWarning } from "./boot_session.js";
import { buildAllPages, installNav, resolveInitialPage } from "./boot_nav.js";
import {
  renderChangePassword,
  renderLocalGate,
  renderLocalPasswordSetup,
  renderLogin,
} from "./boot_screens.js";

export async function bootstrap() {
  // 启动耗时打点（方案：启动速度优化 P0-1）：相对 bootstrap 入口的各阶段毫秒数。
  const bootT0 = performance.now();
  const bootMark = (stage) =>
    console.debug("[xiaotu] 启动打点 " + stage + " +" + Math.round(performance.now() - bootT0) + "ms");
  try {
    // 启动并行化（方案：启动速度优化 P0-2）：health 与 me 同时发；
    // pages.json 不依赖登录态，提前取，脚本加载仍在登录成功后。
    // 走登录/门禁分支时 pagesPromise 可能无人 await，挂空 catch 防 unhandled rejection。
    const pagesPromise = fetch(API_BASE + "/gen/pages.json").then((r) => r.json());
    pagesPromise.catch(() => {});
    // health 免登录，先拿单机版门禁状态；网络版这些字段恒为 false。
    const [health, me0] = await Promise.all([
      api("GET", "/api/health"),
      api("GET", "/api/me").catch((error) => {
        if (error.status !== 401) throw error;
        return null;
      }),
    ]);
    bootMark("health与me就绪");
    applyHealthState(health);

    const me = await resolveSession(health, me0, {
      renderLocalGate,
      renderLocalPasswordSetup,
      renderLogin,
    });
    if (!me) return;
    if (applySessionMe(me)) {
      renderChangePassword("管理员已重置口令，请设置新口令", bootstrap);
      return;
    }

    // 强制升级拦截：壳内主动取一次状态；浏览器里没有桥，静默跳过。
    requestNativeUpdateStatus(blockMandatoryUpdate);
    // Windows 更新重启后的一次性安装结果提示；浏览器/mac 静默跳过。
    maybeReportInstallResultOnce();
    showDataDirWarning(health);

    const pages = await pagesPromise;
    bootMark("pages.json就绪");
    state.pages = pages;
    // 各 gen 页脚本相互独立（分别注册 window.XiaotuPages[key]），并行加载。
    await Promise.all(pages.map((page) => loadScript(page.script)));
    bootMark("页面脚本加载完成");

    const all = buildAllPages(pages);
    installNav(all);
    if (resolveInitialPage(all)) bootMark("首屏挂载");
  } catch (error) {
    if (error.status === 401) {
      renderLogin("请使用用户名与口令登录", bootstrap);
    } else {
      showNotice("加载失败: " + error.message, "error");
    }
  }
}
