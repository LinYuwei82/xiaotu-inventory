/* app/documents.js：单据列表的筛选条件持久化与列表装配。
 * 筛选表单同步/收集见 documents_filters.js，请求见 documents_data.js，
 * 结构与渲染见 documents_list_view.js。
 */
import {
  defaultDocFilter,
  readSavedDocFilter,
  writeSavedDocFilter,
} from "./documents_filter_store.js";
import { bindDocumentFilterControls, collectDocumentFilter, syncDocumentFilterForm } from "./documents_filters.js";
import { documentFilterRefs, documentListShellHtml } from "./documents_list_view.js";
import { fetchDocumentPage } from "./documents_data.js";

export { documentAmountValid } from "./documents_filters.js";

// columns: [{title, cell(doc), actions?}]；返回表格 DOM 与可按 id 取行的接口。
export function createDocumentList(options) {
  const docType = options.docType;
  const columns = options.columns;
  const emptyText = options.emptyText || "没有符合条件的单据";
  const pageSize = options.pageSize || 20;
  const mount = options.mount;
  const state = {
    filter: readSavedDocFilter(docType) || defaultDocFilter(),
    rows: [],
    totalCount: 0,
    totalAmountCents: 0,
    page: 1,
    pageSize,
    loading: false,
    requestSeq: 0,
  };

  mount.innerHTML = documentListShellHtml();
  const refs = documentFilterRefs(mount);
  const fetchPage = () =>
    fetchDocumentPage(state, { docType, pageSize, refs, columns, emptyText });

  async function reload() {
    const next = collectDocumentFilter(refs);
    if (!next) return;
    state.filter = next;
    writeSavedDocFilter(docType, state.filter);
    await fetchPage();
  }

  syncDocumentFilterForm(refs, state.filter);
  bindDocumentFilterControls(refs, state, { docType, reload, fetchPage });

  return {
    table: refs.table,
    reload,
    rowById(id) {
      return state.rows.find((doc) => doc.id === id);
    },
    get rows() {
      return state.rows;
    },
  };
}
