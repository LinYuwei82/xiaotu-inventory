/* app/documents_filters.js：单据列表的筛选表单同步与条件收集。
 * 由 documents.js 拆出；金额校验文案与「展开才生效」的规则保持不变。
 */
import { showNotice } from "./core_state.js";
import { defaultDocFilter, DOC_FILTER_STATUS, writeSavedDocFilter } from "./documents_filter_store.js";

export function documentAmountValid(value) {
  return value === "" || /^\d+(\.\d{1,2})?$/.test(value);
}

export function syncDocumentFilterForm(refs, filter) {
  refs.keywordInput.value = filter.keyword;
  refs.dateFromInput.value = filter.date_from;
  refs.dateToInput.value = filter.date_to;
  refs.statusField.value = filter.status;
  refs.amountMinInput.value = filter.amount_min;
  refs.amountMaxInput.value = filter.amount_max;
  refs.amountFields.hidden = !filter.amount_open;
  refs.amountToggle.textContent = filter.amount_open ? "收起金额" : "金额";
}

// 从表单收集条件；金额只在展开时生效，收起时一律按清空处理。
export function collectDocumentFilter(refs) {
  const next = {
    keyword: refs.keywordInput.value.trim(),
    date_from: refs.dateFromInput.value,
    date_to: refs.dateToInput.value,
    status: DOC_FILTER_STATUS.includes(refs.statusField.value) ? refs.statusField.value : "",
    amount_min: "",
    amount_max: "",
    amount_open: !refs.amountFields.hidden,
  };
  if (next.amount_open) {
    next.amount_min = refs.amountMinInput.value.trim();
    next.amount_max = refs.amountMaxInput.value.trim();
    if (!documentAmountValid(next.amount_min) || !documentAmountValid(next.amount_max)) {
      showNotice("金额最多两位小数，请检查金额区间", "error");
      return null;
    }
  }
  return next;
}

// 绑定筛选区交互；页面状态（页码/加载中）仍由 documents.js 持有。
export function bindDocumentFilterControls(refs, state, handlers) {
  refs.filters.addEventListener("submit", (event) => {
    event.preventDefault();
    state.page = 1;
    handlers.reload();
  });
  const onFilterChange = () => {
    state.page = 1;
    handlers.reload();
  };
  refs.keywordInput.addEventListener("change", onFilterChange);
  refs.dateFromInput.addEventListener("change", onFilterChange);
  refs.dateToInput.addEventListener("change", onFilterChange);
  refs.statusField.addEventListener("change", onFilterChange);
  refs.amountMinInput.addEventListener("change", () => {
    if (!refs.amountFields.hidden) onFilterChange();
  });
  refs.amountMaxInput.addEventListener("change", () => {
    if (!refs.amountFields.hidden) onFilterChange();
  });
  refs.filters.querySelector('[data-role="filter-reset"]').addEventListener("click", () => {
    state.filter = defaultDocFilter();
    state.page = 1;
    syncDocumentFilterForm(refs, state.filter);
    writeSavedDocFilter(handlers.docType, state.filter);
    handlers.fetchPage();
  });
  refs.amountToggle.addEventListener("click", () => {
    if (refs.amountFields.hidden) {
      refs.amountFields.hidden = false;
      refs.amountToggle.textContent = "收起金额";
      state.filter = { ...state.filter, amount_open: true };
      writeSavedDocFilter(handlers.docType, state.filter);
      return;
    }
    // 收起即清空金额条件，并立即按新条件回到第一页。
    refs.amountFields.hidden = true;
    refs.amountToggle.textContent = "金额";
    refs.amountMinInput.value = "";
    refs.amountMaxInput.value = "";
    state.page = 1;
    handlers.reload();
  });
  refs.prevButton.addEventListener("click", () => {
    if (state.loading || state.page <= 1) return;
    state.page -= 1;
    handlers.fetchPage();
  });
  refs.nextButton.addEventListener("click", () => {
    if (state.loading) return;
    state.page += 1;
    handlers.fetchPage();
  });
}
