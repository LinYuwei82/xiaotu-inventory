/* app/admin_settings_remember.js：单机版本机免输设置与钥匙串凭据。 */
import { showNotice } from "./core_state.js";
import { askConfirm } from "./core_dialog.js";
import { api } from "./core_api.js";
import { clearRememberToken, saveRememberToken } from "./core.js";

function rememberStateText(data) {
  if (data.enabled === false) return "当前：每次启动都要输入本机口令。";
  return data.has_token
    ? "当前：30 天内免输；系统钥匙串中已有凭据。"
    : "当前：30 天内免输；下次输入口令后写入系统钥匙串。";
}

export function bindRememberCard(card) {
  if (!card) return;
  const state = card.querySelector('[data-role="local-remember-state"]');
  const onInput = card.querySelector('input[value="on"]');
  const offInput = card.querySelector('input[value="off"]');

  async function refreshRemember() {
    const data = await api("GET", "/api/local/remember/setting");
    const enabled = data.enabled !== false;
    onInput.checked = enabled;
    offInput.checked = !enabled;
    state.textContent = rememberStateText(data);
  }

  async function saveRemember() {
    const enabled = onInput.checked;
    try {
      const result = await api("PUT", "/api/local/remember/setting", { enabled });
      if (enabled && result.remember_token) {
        if (!(await saveRememberToken(result.remember_token))) {
          showNotice("设置已保存，但未能写入系统钥匙串；下次启动仍需输入口令", "error");
          await refreshRemember();
          return;
        }
      } else if (!enabled) {
        await clearRememberToken();
      }
      await refreshRemember();
      showNotice("本机免输设置已保存", "ok");
    } catch (error) {
      showNotice(error.message, "error");
    }
  }

  async function clearRemember() {
    if (!(await askConfirm("清除后，下次启动需要重新输入本机口令。", {
      okText: "清除",
      cancelText: "取消",
    }))) return;
    try {
      await api("POST", "/api/local/remember/clear");
      await clearRememberToken();
      await refreshRemember();
      showNotice("本机记忆已清除", "ok");
    } catch (error) {
      showNotice(error.message, "error");
    }
  }

  card.querySelector('[data-role="local-remember-save"]').addEventListener("click", saveRemember);
  card.querySelector('[data-role="local-remember-clear"]').addEventListener("click", clearRemember);
  refreshRemember().catch((error) => showNotice(error.message, "error"));
}
