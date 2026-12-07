/* app/boot_session.js：启动期健康检查落地、登录分支与数据目录提示。
 * 由 boot.js 拆出；页面渲染由调用方以 ui 回调注入，避免反向依赖。
 */
import { api } from "./core_api.js";
import { main, state } from "./core_state.js";
import { clearBootstrapHash, tryRememberedLogin } from "./boot_auth.js";

// 把 /api/health 的结果落到全局状态与侧栏，返回是否单机版。
export function applyHealthState(health) {
  state.edition = health.edition || "";
  state.mode = health.mode || "";
  state.localGate = health.local_gate || {};
  const isLocal = health.mode === "local";
  document.getElementById("mode-label").textContent = isLocal ? "单机版" : "网络版";
  document.getElementById("health").textContent =
    "v" + health.version + " · schema v" + health.schema_version;
  return isLocal;
}

export function applySessionMe(me) {
  state.csrf = me.csrf || state.csrf;
  state.permissions = me.permissions || [];
  return !!me.must_change_password;
}

// 未登录时按单机版门禁 / 一次性 token / 普通登录分流；返回 null 表示已切到登录页。
export async function resolveSession(health, me0, ui) {
  let me = me0;
  if (me) return me;
  const isLocal = health.mode === "local";
  const localGate = health.local_gate || {};
  // 已设本机口令：先试钥匙串里的长期凭据，失败再出门禁页；
  // 启动链接里的一次性 token 不参与自动登录。
  if (isLocal && localGate.password_required) {
    clearBootstrapHash();
    const remembered = await tryRememberedLogin();
    if (!remembered.ok) {
      ui.renderLocalGate(remembered.message);
      return null;
    }
    return api("GET", "/api/me");
  }
  // 有数据但从未设过口令：问一次；新装无数据不打扰。
  if (isLocal && localGate.prompt_set_password) {
    ui.renderLocalPasswordSetup();
    return null;
  }
  return sessionFromHashToken(ui);
}

// 启动链接里的 #t=token：换取会话，失败按本机口令门禁处理；无 token 回登录页。
async function sessionFromHashToken(ui) {
  const hash = location.hash || "";
  const match = /(?:^#|&)t=([0-9a-f]+)/.exec(hash);
  if (!match) {
    ui.renderLogin("请使用用户名与口令登录");
    return null;
  }
  try {
    const session = await api("POST", "/api/session", { token: match[1] });
    state.csrf = session.csrf || "";
  } catch (error) {
    // health 读取后口令被另一个页面设置：同样回到门禁页。
    if (error.code === "LOCAL_PASSWORD_REQUIRED") {
      clearBootstrapHash();
      ui.renderLocalGate();
      return null;
    }
    throw error;
  }
  clearBootstrapHash();
  return api("GET", "/api/me");
}

// 数据目录位于同步盘时由服务端给出提示，登录后常驻在页面顶部。
export function showDataDirWarning(health) {
  let warningNode = document.getElementById("data-warning");
  if (!warningNode) {
    warningNode = document.createElement("div");
    warningNode.id = "data-warning";
    warningNode.className = "notice warn";
    main.prepend(warningNode);
  }
  warningNode.textContent = health.data_dir_warning || "";
  warningNode.hidden = !health.data_dir_warning;
}
