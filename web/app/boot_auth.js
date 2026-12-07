/* app/boot_auth.js：启动期的本机口令登录与免输凭据（钥匙串）。
 * 由 boot.js 拆出；不含任何页面渲染。
 */
import { api } from "./core_api.js";
import { state } from "./core_state.js";
import { clearRememberToken, keychainAvailable, keychainCall, saveRememberToken } from "./core.js";

export function clearBootstrapHash() {
  if (location.hash) {
    history.replaceState(null, "", location.pathname + location.search);
  }
}

// 单机版本机口令门禁：只收口令，内部仍按内置 admin 登录；不带用户名输入框。
// 登录成功后按「30 天免输 / 每次都要输」决定是否把服务端签发的凭据写进钥匙串。
export async function localPasswordLogin(password) {
  const gate = state.localGate || {};
  const remember = gate.remember_enabled !== false && keychainAvailable();
  const result = await api("POST", "/api/login", {
    username: "admin",
    password,
    remember,
  });
  state.csrf = result.csrf || "";
  if (result.remember_token) {
    await saveRememberToken(result.remember_token);
  } else {
    await clearRememberToken();
  }
  return result;
}

// 钥匙串里有凭据就先换会话；过期、被清除或时钟回拨时清掉本地凭据并回口令页。
export async function tryRememberedLogin() {
  if (!keychainAvailable()) return { ok: false, message: "" };
  const stored = await keychainCall("get");
  const token = stored && stored.ok ? stored.token : "";
  if (!token) return { ok: false, message: "" };
  try {
    const result = await api("POST", "/api/local/remember", { token });
    state.csrf = result.csrf || "";
    return { ok: true };
  } catch (error) {
    if (error.status === 401 || error.code === "REMEMBER_TOKEN_INVALID") {
      await clearRememberToken();
      return { ok: false, message: error.message || "本机免输已失效，请重新输入口令" };
    }
    return { ok: false, message: "" };
  }
}
