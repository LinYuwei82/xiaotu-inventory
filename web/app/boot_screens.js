/* app/boot_screens.js：启动期的登录/口令/改密页面。
 * 由 boot.js 拆出；restart 是重新执行启动流程的回调，避免页面模块反向依赖 boot。
 */
import { api } from "./core_api.js";
import { main, nav, notice, showNotice, state } from "./core_state.js";
import { escapeHtml } from "./core_format.js";
import { updateNetworkBanner } from "./core_draft.js";
import { clearBootstrapHash, localPasswordLogin } from "./boot_auth.js";

function resetScreen(modeLabel) {
  state.current = null;
  nav.innerHTML = "";
  document.getElementById("mode-label").textContent = modeLabel;
  document.getElementById("health").textContent = "";
  notice.hidden = true;
  // 保留 #notice 与两条顶部提示，避免重新登录后 showNotice 写到已脱离文档的节点上。
  main.querySelectorAll(":scope > *").forEach((node) => {
    if (node !== notice && node.id !== "data-warning" && node.id !== "network-warning") {
      node.remove();
    }
  });
  const card = document.createElement("div");
  card.className = "login-card";
  main.appendChild(card);
  updateNetworkBanner();
  return card;
}

export function renderLocalGate(message, restart) {
  const card = resetScreen("单机版");
  card.innerHTML = `
        <h2>小兔进销存</h2>
        <p class="hint">${escapeHtml(message || "请输入本机口令")}</p>
        <form data-role="local-gate-form">
          <label>本机口令<input name="password" type="password" autocomplete="current-password" required /></label>
          <button class="btn" type="submit">进入</button>
        </form>`;
  const form = card.querySelector("form");
  form.addEventListener("submit", async (event) => {
    event.preventDefault();
    try {
      await localPasswordLogin(form.password.value);
      clearBootstrapHash();
      await restart();
    } catch (error) {
      showNotice(error.message, "error");
    }
  });
}

// 老库第一次升级：已有数据但没有本机口令，问一次；跳过就保持 token 自动登录。
export function renderLocalPasswordSetup(restart) {
  const card = resetScreen("单机版");
  card.innerHTML = `
        <h2>设置本机口令</h2>
        <p class="hint">这台机器已有数据。设置口令后，下次启动需要先输入口令才能进入；也可以跳过，跳过则保持双击直接进入。</p>
        <form data-role="local-password-setup">
          <label>口令<input name="password" type="password" autocomplete="new-password" minlength="8" required /></label>
          <label>确认口令<input name="confirm" type="password" autocomplete="new-password" minlength="8" required /></label>
          <p class="hint">口令长度 8–128 个字符</p>
          <div class="form-actions">
            <button class="btn primary" type="submit">设置口令</button>
            <button class="btn" type="button" data-role="skip">跳过</button>
          </div>
        </form>`;
  const form = card.querySelector("form");
  form.addEventListener("submit", async (event) => {
    event.preventDefault();
    if (form.password.value !== form.confirm.value) {
      showNotice("两次输入的口令不一致", "error");
      return;
    }
    try {
      await api("POST", "/api/local/password", { password: form.password.value });
      await localPasswordLogin(form.password.value);
      clearBootstrapHash();
      await restart();
    } catch (error) {
      showNotice(error.message, "error");
    }
  });
  card.querySelector('[data-role="skip"]').addEventListener("click", async () => {
    try {
      await api("POST", "/api/local/password/skip");
      await restart();
    } catch (error) {
      showNotice(error.message, "error");
    }
  });
}

export function renderLogin(message, restart) {
  const card = resetScreen("请登录");
  card.innerHTML = `
        <h2>登录 小兔进销存</h2>
        <p class="hint">${escapeHtml(message || "请输入用户名与口令")}</p>
        <form data-role="login-form">
          <label>用户名<input name="username" autocomplete="username" required /></label>
          <label>口令<input name="password" type="password" autocomplete="current-password" required /></label>
          <button class="btn" type="submit">登录</button>
        </form>`;
  const form = card.querySelector("form");
  form.addEventListener("submit", async (event) => {
    event.preventDefault();
    try {
      const result = await api("POST", "/api/login", {
        username: form.username.value.trim(),
        password: form.password.value,
      });
      state.csrf = result.csrf || "";
      if (result.must_change_password) {
        renderChangePassword("管理员已重置口令，请设置新口令", restart);
        return;
      }
      await restart();
    } catch (error) {
      showNotice(error.message, "error");
    }
  });
}

// 强制改密：登录后才进入；除改密与退出外的接口都会被服务端拒绝。
export function renderChangePassword(message, restart) {
  const card = resetScreen("请修改口令");
  card.innerHTML = `
        <h2>修改口令</h2>
        <p class="hint">${escapeHtml(message || "首次登录或口令被重置，请先修改口令")}</p>
        <form data-role="change-password-form">
          <label>原口令<input name="old_password" type="password" autocomplete="current-password" required /></label>
          <label>新口令<input name="new_password" type="password" autocomplete="new-password" minlength="8" required /></label>
          <label>确认新口令<input name="confirm_password" type="password" autocomplete="new-password" minlength="8" required /></label>
          <p class="hint">口令长度 8–128 个字符</p>
          <button class="btn" type="submit">保存并继续</button>
        </form>`;
  const form = card.querySelector("form");
  form.addEventListener("submit", async (event) => {
    event.preventDefault();
    if (form.new_password.value !== form.confirm_password.value) {
      showNotice("两次输入的新口令不一致", "error");
      return;
    }
    try {
      const result = await api("POST", "/api/password/change", {
        old_password: form.old_password.value,
        new_password: form.new_password.value,
      });
      state.csrf = result.csrf || state.csrf;
      await restart();
    } catch (error) {
      showNotice(error.message, "error");
    }
  });
}
