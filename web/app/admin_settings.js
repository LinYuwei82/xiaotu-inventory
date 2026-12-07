/* app/admin_settings.js：系统参数页（公司抬头、负库存、会话超时、成本口径与本机免输）。
 * 由 admin.js 拆出，供 pages.js 与入口共同加载。
 */
import { can, showNotice, state } from "./core_state.js";
import { api } from "./core_api.js";
import { keychainAvailable } from "./core.js";
import { settingPageHtml } from "./admin_settings_view.js";
import { bindRememberCard } from "./admin_settings_remember.js";

function settingInputs(form) {
  return (name) => form.querySelector('[data-field="' + name + '"]');
}

function renderNegativeState(input, target) {
  target.textContent = input("allow_negative_stock").checked
    ? "当前：开启（出库超库存会形成负结存）"
    : "当前：关闭（出库超库存会被拒绝）";
}

function renderBasisState(target, settings) {
  const label = settings.cost_basis === "NET" ? "不含税净额" : "含税价";
  target.textContent = settings.cost_basis_changed_at
    ? "当前：" + label + "；切换于 " + settings.cost_basis_changed_at + "，只影响新审核单据"
    : "当前：" + label + "；尚未切换过口径，只影响新审核单据";
}

function fillSettingsForm(input, data) {
  const company = data.company || {};
  input("name").value = company.name || "";
  input("phone").value = company.phone || "";
  input("address").value = company.address || "";
  input("allow_negative_stock").checked = data.allow_negative_stock === true;
  input("session_idle_minutes").value = data.session_idle_minutes || 30;
  input("session_absolute_hours").value = data.session_absolute_hours || 12;
  input("cost_basis").value = data.cost_basis === "NET" ? "NET" : "INCLUSIVE";
}

function settingsPayload(input) {
  return {
    company: {
      name: input("name").value.trim(),
      phone: input("phone").value.trim(),
      address: input("address").value.trim(),
    },
    allow_negative_stock: input("allow_negative_stock").checked,
    session_idle_minutes: Number(input("session_idle_minutes").value),
    session_absolute_hours: Number(input("session_absolute_hours").value),
    cost_basis: input("cost_basis").value,
  };
}

async function saveSettings(ctx) {
  if (!ctx.writable) return;
  try {
    await api("PUT", "/api/settings", settingsPayload(ctx.input));
    renderNegativeState(ctx.input, ctx.negativeState);
    renderBasisState(ctx.basisState, await api("GET", "/api/settings"));
    showNotice("系统参数已保存", "ok");
  } catch (error) {
    showNotice(error.message, "error");
  }
}

// 只开放公司抬头三项；编号规则、日期与金额格式仍是固定口径，只读展示。
export async function settingPage(mount) {
  const writable = can("setting.write");
  const showLocalRemember =
    state.mode === "local" &&
    (state.localGate || {}).password_required === true &&
    writable &&
    keychainAvailable();
  mount.innerHTML = settingPageHtml(writable, showLocalRemember);
  const form = mount.querySelector('[data-role="form"]');
  const ctx = {
    writable,
    input: settingInputs(form),
    negativeState: mount.querySelector('[data-role="negative-state"]'),
    basisState: mount.querySelector('[data-role="basis-state"]'),
  };
  try {
    const data = await api("GET", "/api/settings");
    fillSettingsForm(ctx.input, data);
    renderNegativeState(ctx.input, ctx.negativeState);
    renderBasisState(ctx.basisState, data);
  } catch (error) {
    showNotice(error.message, "error");
    return;
  }
  ctx.input("allow_negative_stock").addEventListener("change", () => {
    renderNegativeState(ctx.input, ctx.negativeState);
  });
  form.addEventListener("submit", (event) => {
    event.preventDefault();
    saveSettings(ctx);
  });
  bindRememberCard(mount.querySelector('[data-role="local-remember"]'));
}
