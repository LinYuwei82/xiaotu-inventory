/* app/documents_data.js：单据列表的查询与状态落地。
 * 由 documents.js 拆出；只处理请求与分页状态，渲染交给 documents_list_view。
 */
import { showNotice } from "./core_state.js";
import { api } from "./core_api.js";
import { renderDocumentList } from "./documents_list_view.js";

export async function fetchDocumentPage(state, ctx) {
  const seq = ++state.requestSeq;
  state.loading = true;
  const params = documentQuery(state.filter, state.page, ctx);
  try {
    const result = await api("GET", "/api/documents?" + params.toString());
    if (seq !== state.requestSeq) return;
    applyDocumentPage(state, result, ctx);
  } catch (error) {
    if (seq === state.requestSeq) showNotice(error.message, "error");
  } finally {
    if (seq === state.requestSeq) state.loading = false;
  }
}

function applyDocumentPage(state, result, ctx) {
  state.rows = result && Array.isArray(result.rows) ? result.rows : [];
  state.totalCount = Number(result && result.total_count) || 0;
  state.totalAmountCents = Number(result && result.total_amount_cents) || 0;
  state.page = Number(result && result.page) || state.page;
  renderDocumentList(state, ctx.refs, ctx.columns, ctx.emptyText);
}

function documentQuery(filter, page, ctx) {
  const params = new URLSearchParams();
  params.set("doc_type", ctx.docType);
  params.set("page", String(page));
  params.set("page_size", String(ctx.pageSize));
  params.set("keyword", filter.keyword);
  params.set("date_from", filter.date_from);
  params.set("date_to", filter.date_to);
  params.set("status", filter.status);
  params.set("amount_min", filter.amount_open ? filter.amount_min : "");
  params.set("amount_max", filter.amount_open ? filter.amount_max : "");
  return params;
}
