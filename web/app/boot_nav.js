/* app/boot_nav.js：启动期的页面索引、侧栏安装与首屏路由。
 * 由 boot.js 拆出；页面注册仍由 pages.js / gen/pages.json 决定。
 */
import { can, editionAllows, nav, state } from "./core_state.js";
import {
  buildNav,
  expandGroup,
  goToPage,
  hashPageKey,
  mountPage,
  navHtml,
  readNavState,
  replaceHash,
  writeNavState,
} from "./shell.js";
import { FIXED_PAGES } from "./pages.js";

export function buildAllPages(pages) {
  return [
    ...pages.map((page) => ({
      key: page.key,
      title: page.title,
      group: page.group || "",
      permission: page.permission || "",
      render: (mount, ui) => window.XiaotuPages[page.key].render(mount, ui),
    })),
    ...FIXED_PAGES,
  ].filter(
    (page) =>
      (!page.permission || can(page.permission)) &&
      (!page.capability || editionAllows(page.capability))
  );
}

export function installNav(all) {
  nav.innerHTML = navHtml(buildNav(all));
  nav.addEventListener("click", (event) => {
    const toggle = event.target.closest("[data-group-toggle]");
    if (toggle) {
      const group = toggle.closest(".nav-group");
      const key = group.classList.contains("open") ? "" : group.dataset.group;
      expandGroup(key);
      writeNavState("xiaotu.nav.group", key);
      return;
    }
    const button = event.target.closest("button[data-key]");
    if (!button) return;
    const page = all.find((item) => item.key === button.dataset.key);
    if (page) goToPage(page);
  });
}

// 路由优先：hash > 上次页面 > 默认页；无权或未知 key 回退到默认页。
export function resolveInitialPage(all) {
  state.allPages = all;
  const hashKey = hashPageKey();
  const savedPage = readNavState("xiaotu.nav.page");
  const initial =
    all.find((page) => page.key === hashKey) ||
    all.find((page) => page.key === savedPage) ||
    all[0];
  if (!initial) return false;
  if (hashKey !== initial.key) replaceHash(initial.key);
  mountPage(initial);
  return true;
}
