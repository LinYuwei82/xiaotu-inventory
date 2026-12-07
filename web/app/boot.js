/* app/boot.js：启动入口：注册全局事件并触发一次启动流程。
 * 登录/门禁页面见 boot_screens.js，流程编排见 boot_flow.js。
 */
import { setUnauthorizedHandler } from "./core_api.js";
import { flushActiveDraft } from "./core_draft.js";
import { hasUnsaved } from "./core.js";
import { handleHashChange } from "./shell.js";
import { bootstrap } from "./boot_flow.js";
import { renderLogin } from "./boot_screens.js";

// 401 会话过期时由 core_api 回调，依赖方向改为 boot -> core_api，消除循环。
setUnauthorizedHandler((message) => renderLogin(message, bootstrap));

window.addEventListener("hashchange", handleHashChange);
// goToPage 改用 pushState 之后，浏览器前进/后退不再触发 hashchange，改由 popstate 驱动。
window.addEventListener("popstate", handleHashChange);
// 关闭窗口或刷新时的浏览器原生提示。只对 --server 的普通浏览器有效；
// 单机版 WKWebView 不执行 beforeunload，关窗不会弹确认，需在文档中注明。
window.addEventListener("beforeunload", (event) => {
  flushActiveDraft();
  if (!hasUnsaved()) return;
  event.preventDefault();
  event.returnValue = "";
});
bootstrap();
