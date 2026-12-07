/* app/update_render.js：软件更新页面入口（壳内原生更新 / 浏览器服务端更新两条路径）。
 * 两条路径的渲染分别见 update_render_native.js / update_render_server.js。
 */
import { nativeUpdateBridge } from "./update_bridge.js";
import { renderNativeUpdate } from "./update_render_native.js";
import { renderServerUpdateCard } from "./update_render_server.js";

export async function renderUpdateCard(mount) {
  const card = mount.querySelector('[data-role="update"]');
  if (!card) return;
  // 桌面壳内：检查走壳内清单验签（Ed25519），安装交给原生完成；
  // 浏览器访问时没有该桥，仍走服务端更新源。
  const nativeBridge = nativeUpdateBridge();
  if (nativeBridge && nativeBridge.xiaotuUpdateCheckNow) {
    renderNativeUpdate(card, nativeBridge);
    return;
  }
  await renderServerUpdateCard(card);
}
