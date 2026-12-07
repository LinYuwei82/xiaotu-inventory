/* app/masterdata_merge.js：客户/供应商档案合并面板：候选预览、执行合并与撤销。
 * 由 masterdata.js 拆出；页面状态通过 ctx 传入。
 */
import { api, invalidateMergedTraders } from "./core_api.js";
import { askConfirm } from "./core_dialog.js";
import { showNotice } from "./core_state.js";
import { mergeLogsHtml, mergePanelHtml } from "./masterdata_view.js";

function mergeElements(mount) {
  return {
    mergeCard: mount.querySelector('[data-role="merge-card"]'),
    mergeBody: mount.querySelector('[data-role="merge-body"]'),
    mergeHint: mount.querySelector('[data-role="merge-hint"]'),
    mergeLog: mount.querySelector('[data-role="merge-log"]'),
  };
}

function renderMergeLogs(state) {
  if (state.mergeLog) state.mergeLog.innerHTML = mergeLogsHtml(state.mergeLogs);
}

async function openMergePanel(ctx, state) {
  if (!state.mergeCard) return;
  const role = ctx.def.key === "customer" ? "customer" : "supplier";
  state.mergeCard.hidden = false;
  state.mergeHint.textContent = "正在读取候选与合并记录…";
  try {
    const [partners, preview, logs] = await Promise.all([
      api("GET", "/api/partners?role=" + role),
      api("GET", "/api/partners/merge-preview"),
      api("GET", "/api/partners/merge-log?limit=10"),
    ]);
    state.mergePreview = preview;
    state.mergeLogs = logs;
    state.mergePartners = partners.filter((row) => !row.merged_into && row.status);
    state.mergeHint.textContent =
      `候选组 ${preview.groups} 组（高置信 ${preview.high}、中高 ${preview.medium}、` +
      `仅名称 ${preview.name_only}）。仅名称相同属低置信，不会自动合并，请逐组核对。`;
    state.mergeBody.innerHTML = mergePanelHtml(state.mergePartners, ctx.def.key);
    renderMergeLogs(state);
  } catch (error) {
    state.mergeHint.textContent = "读取失败：" + error.message;
  }
}

function selectedMergeSources(state) {
  return Array.from(state.mergeBody.querySelectorAll("input[data-merge-source]:checked"))
    .map((input) => Number(input.value))
    .filter(Boolean);
}

function selectedMergeTarget(state, key) {
  const input = state.mergeBody.querySelector(`input[name="merge-target-${key}"]:checked`);
  return input ? Number(input.value) : 0;
}

function matchedCandidateText(state, names) {
  const candidates = (state.mergePreview && state.mergePreview.candidates) || [];
  const matched = candidates.filter((group) =>
    (group.rows || []).some((row) => names.includes(row.name))
  );
  return matched.length
    ? matched.map((group) => group.match + "：" + group.match_value).join("；")
    : "未命中自动候选，按人工选择合并";
}

async function confirmMerge(state, target, selected) {
  const byId = new Map(state.mergePartners.map((row) => [row.id, row]));
  const names = selected.map((id) => (byId.get(id) || {}).name || "#" + id);
  const targetName = (byId.get(target) || {}).name || "#" + target;
  const matchText = matchedCandidateText(state, names);
  const ok = await askConfirm(
    `将把以下 ${selected.length} 条档案合并到「${targetName}」：\n` +
      names.join("、") +
      `\n\n预览结果：${matchText}\n\n` +
      "合并后这些档案不再出现在列表与下拉，历史台账、账龄与对账单归到保留档案。确认继续？",
    { okText: "确认合并" }
  );
  return ok ? targetName : "";
}

async function runMerge(ctx, state) {
  const target = selectedMergeTarget(state, ctx.def.key);
  if (!target) {
    showNotice("请选择保留档案", "error");
    return;
  }
  const selected = selectedMergeSources(state).filter((id) => id !== target);
  if (!selected.length) {
    showNotice("请至少勾选一条要并入的档案，且不能只选保留档案", "error");
    return;
  }
  const targetName = await confirmMerge(state, target, selected);
  if (!targetName) return;
  try {
    const result = await api("POST", "/api/partners/merge", {
      target_id: target,
      source_ids: selected,
    });
    invalidateMergedTraders();
    state.mergeCard.hidden = true;
    showNotice(`已合并 ${selected.length} 条到「${result.target_name || targetName}」`);
    await ctx.reload();
  } catch (error) {
    showNotice(error.message, "error");
    await openMergePanel(ctx, state);
  }
}

async function undoMerge(ctx, state, button) {
  const logId = Number(button.dataset.log);
  const ok = await askConfirm(
    `撤销合并到「${button.dataset.name || ""}」？\n` +
      "仅在合并后没有新业务写入被合并档案时才允许撤销。",
    { okText: "确认撤销" }
  );
  if (!ok) return;
  try {
    await api("POST", "/api/partners/undo", { log_id: logId });
    invalidateMergedTraders();
    state.mergeCard.hidden = true;
    showNotice("已撤销合并");
    await ctx.reload();
  } catch (error) {
    showNotice(error.message, "error");
    await openMergePanel(ctx, state);
  }
}

export function bindMergePanel(ctx) {
  const state = { mergePreview: null, mergePartners: [], mergeLogs: [], ...mergeElements(ctx.mount) };
  if (!state.mergeCard) return;
  state.mergeCard.addEventListener("click", async (event) => {
    const button = event.target.closest("button");
    if (!button) return;
    if (button.dataset.role === "merge-close") {
      state.mergeCard.hidden = true;
    } else if (button.dataset.role === "merge-run") {
      await runMerge(ctx, state);
    } else if (button.dataset.role === "undo") {
      await undoMerge(ctx, state, button);
    }
  });
  const openButton = ctx.mount.querySelector('[data-role="merge-open"]');
  if (openButton) openButton.addEventListener("click", () => openMergePanel(ctx, state));
}
