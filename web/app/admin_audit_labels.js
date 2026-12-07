/* app/admin_audit_labels.js：审计日志的枚举字典与展示层翻译。
 * 由 admin_audit.js 拆出，供审计页与摘要翻译共用。
 */

// ---------- 审计日志 ----------
export const AUDIT_ENTITIES = [
  ["", "全部对象"],
  ["document", "单据"],
  ["doc_header", "单据（信用额度）"],
  ["item", "商品"],
  ["item_category", "商品分类"],
  ["unit", "计量单位"],
  ["warehouse", "仓库"],
  ["customer", "客户"],
  ["supplier", "供应商"],
  ["employee", "职员"],
  ["settlement", "核销单"],
  ["fund_account", "资金账户"],
  ["print_template", "打印模板"],
  ["user", "用户"],
  ["auth", "登录"],
  ["report", "报表"],
  ["database", "数据库"],
  ["setting", "系统参数"],
  ["opening_stock", "库存期初"],
  ["opening_receivable", "应收期初"],
  ["opening_payable", "应付期初"],
  ["opening_fund", "资金期初"],
];
export const AUDIT_ACTIONS = {
  create: "新建",
  update: "修改",
  delete: "删除",
  save_draft: "存草稿",
  update_draft: "修改草稿",
  delete_draft: "删除草稿",
  approve: "审核",
  reverse: "反审核",
  convert_order: "订单转出库",
  close_order: "关闭订单",
  set_password: "重置口令",
  change_password: "修改口令",
  account_locked: "账号锁定",
  login: "登录",
  login_failed: "登录失败",
  export: "导出",
  backup: "备份",
  restore: "恢复",
  import: "导入",
  credit_over_limit: "超信用额度",
  role_change: "角色变更",
};
export const AUDIT_ROLES = { admin: "管理员", operator: "操作员", viewer: "只读" };
export const AUDIT_SETTING_KEYS = {
  company_name: "公司名称",
  company_phone: "联系电话",
  company_address: "公司地址",
};
export function auditEntityLabel(code) {
  const found = AUDIT_ENTITIES.find(([value]) => value === code);
  return found ? found[1] : code;
}
export function auditActionLabel(row) {
  if (row.action === "reverse") {
    return row.entity === "settlement" ? "反核销" : "反审核";
  }
  return AUDIT_ACTIONS[row.action] || row.action;
}
export function auditRoleLabel(code) {
  return AUDIT_ROLES[code] || code || "—";
}
export function auditMoney(cents) {
  const value = Number(cents || 0) / 100;
  return (
    value.toLocaleString("zh-CN", { minimumFractionDigits: 2, maximumFractionDigits: 2 }) +
    " 元"
  );
}
export function auditHasValue(value) {
  return value !== undefined && value !== null && String(value).trim() !== "";
}
