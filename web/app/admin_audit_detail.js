/* app/admin_audit_detail.js：审计摘要的展示层翻译。
 * 由 admin_audit.js 拆出；detail 仍按后端写入的 JSON/纯文本保存，
 * 未知结构或解析失败一律原样显示，不吞内容也不报错。
 */
import { bizTypeText } from "./core_format.js";
import { AUDIT_SETTING_KEYS, auditHasValue, auditMoney, auditRoleLabel } from "./admin_audit_labels.js";

export function auditDetailText(row, accountNames) {
  const raw = row.detail || "";
  if (!raw) {
    return row.action === "reverse" ? "红字回冲" : "—";
  }
  let data = null;
  try {
    data = JSON.parse(raw);
  } catch (error) {
    return raw;
  }
  if (!isPlainData(data)) {
    return raw;
  }
  if (data.doc_type && ["approve", "save_draft", "update_draft"].includes(row.action)) {
    return auditDocTypeText(data);
  }
  if (row.action === "convert_order" && data.out_doc_no) {
    return auditConvertText(data);
  }
  return auditEntityText(row, data, accountNames, raw);
}

// 按对象类型分发；未识别的结构仍原样返回 detail。
function auditEntityText(row, data, accountNames, raw) {
  if (row.entity === "settlement") {
    return auditSettlementText(row, data, accountNames, raw);
  }
  if (row.entity === "user") {
    return auditUserText(row, data, raw);
  }
  if (row.entity === "setting" && row.action === "update") {
    return auditSettingText(row, data);
  }
  return raw;
}

function isPlainData(data) {
  return !!data && typeof data === "object" && !Array.isArray(data);
}

function auditDocTypeText(data) {
  const parts = [bizTypeText(data.doc_type)];
  if (auditHasValue(data.qty)) parts.push("数量 " + data.qty);
  if (auditHasValue(data.amount_cents)) parts.push("金额 " + auditMoney(data.amount_cents));
  return parts.join(" · ");
}

function auditConvertText(data) {
  return (
    "转出库 " + data.out_doc_no + (auditHasValue(data.qty) ? " · 数量 " + data.qty : "")
  );
}

function auditSettlementText(row, data, accountNames, raw) {
  if (row.action === "reverse") {
    return "原单 " + (data.reverses || "—") + "（红字冲回）";
  }
  if (row.action !== "create") return raw;
  const parts = [Number(data.direction) === -1 ? "付款" : "收款"];
  if (auditHasValue(data.amount_cents)) parts.push("金额 " + auditMoney(data.amount_cents));
  if (auditHasValue(data.account_id)) {
    const id = Number(data.account_id);
    const name = id > 0 ? accountNames.get(id) : "";
    parts.push("账户 " + (name || (id > 0 ? "#" + id : "未指定")));
  }
  return parts.join(" · ");
}

function auditUserText(row, data, raw) {
  if (row.action === "role_change") {
    return "角色从 " + auditRoleLabel(data.from) + " 改为 " + auditRoleLabel(data.to);
  }
  if (row.action === "create" || row.action === "update") {
    const parts = [];
    if (auditHasValue(data.role)) parts.push("角色 " + auditRoleLabel(data.role));
    if (typeof data.active === "boolean") parts.push(data.active ? "启用" : "停用");
    return parts.length ? parts.join(" · ") : raw;
  }
  return raw;
}

function auditSettingText(row, data) {
  const label = AUDIT_SETTING_KEYS[row.entity_no] || row.entity_no || "参数";
  const from = auditHasValue(data.from) ? data.from : "未设置";
  const to = auditHasValue(data.to) ? data.to : "未设置";
  return label + "从 " + from + " 改为 " + to;
}
