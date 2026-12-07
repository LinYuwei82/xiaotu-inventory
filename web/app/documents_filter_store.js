/* app/documents_filter_store.js：单据列表筛选条件的本地持久化与默认值。
 * 由 documents.js 拆出；读取时字段类型不对就整条丢弃，按默认条件（本月）处理。
 */
export const DOC_FILTER_PREFIX = "xt.docFilter.";
export const DOC_FILTER_STATUS = ["", "draft", "approved", "reversed"];

export function isoDateOrEmpty(value) {
  return typeof value === "string" && /^\d{4}-\d{2}-\d{2}$/.test(value) ? value : "";
}

export function readSavedDocFilter(docType) {
  let data = null;
  try {
    const raw = localStorage.getItem(DOC_FILTER_PREFIX + docType);
    if (!raw) return null;
    data = JSON.parse(raw);
  } catch (error) {
    return null;
  }
  if (!data || typeof data !== "object" || Array.isArray(data)) return null;
  return {
    keyword: typeof data.keyword === "string" ? data.keyword : "",
    date_from: isoDateOrEmpty(data.date_from),
    date_to: isoDateOrEmpty(data.date_to),
    status: DOC_FILTER_STATUS.includes(data.status) ? data.status : "",
    amount_min: typeof data.amount_min === "string" ? data.amount_min : "",
    amount_max: typeof data.amount_max === "string" ? data.amount_max : "",
    amount_open: data.amount_open === true,
  };
}

export function writeSavedDocFilter(docType, filter) {
  try {
    localStorage.setItem(DOC_FILTER_PREFIX + docType, JSON.stringify(filter));
  } catch (error) {
    // 本地存储不可用时不记条件，不影响查询。
  }
}

export function defaultDocFilter() {
  const now = new Date();
  const pad = (value) => String(value).padStart(2, "0");
  const month = now.getFullYear() + "-" + pad(now.getMonth() + 1);
  return {
    keyword: "",
    date_from: month + "-01",
    date_to:
      now.getFullYear() + "-" + pad(now.getMonth() + 1) + "-" + pad(now.getDate()),
    status: "",
    amount_min: "",
    amount_max: "",
    amount_open: false,
  };
}
