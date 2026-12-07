/* app/masterdata_import_actions.js：通用 CRUD 的下载按钮、导入上传与错误清单。
 * 由 masterdata_import.js 拆出；接口路径、确认文案与 CSV 列保持不变。
 */
import { API_BASE, showNotice, state } from "./core_state.js";
import { askConfirm } from "./core_dialog.js";
import { csvField, saveText } from "./core_export.js";

export function bindDownloadButton(mount, role, run) {
  const button = mount.querySelector('[data-role="' + role + '"]');
  if (!button) return;
  button.addEventListener("click", async () => {
    try {
      await run();
    } catch (error) {
      showNotice(error.message, "error");
    }
  });
}

async function showImportErrors(def, payload) {
  const errors = payload.errors || [];
  const lines = errors
    .slice(0, 100)
    .map((item) => `第 ${item.row} 行 · ${item.column}：${item.reason}`);
  const more = errors.length > 100 ? `\n…另有 ${errors.length - 100} 条未显示` : "";
  const download = await askConfirm(
    `${payload.message}\n\n${lines.join("\n")}${more}\n\n是否下载完整错误清单？`,
    { okText: "下载清单", cancelText: "关闭" }
  );
  if (!download) return;
  const csv = ["行号,列名,原因"]
    .concat(errors.map((item) => [item.row, item.column, item.reason].map(csvField).join(",")))
    .join("\r\n");
  saveText(def.key + "-import-errors.csv", csv);
}

function importHeaders(file) {
  const headers = {
    "Content-Type":
      "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet",
    "X-File-Name": encodeURIComponent(file.name),
  };
  if (state.csrf) headers["X-CSRF-Token"] = state.csrf;
  return headers;
}

async function uploadImportFile(def, file) {
  const response = await fetch(API_BASE + def.api + "/import", {
    method: "POST",
    credentials: "include",
    headers: importHeaders(file),
    body: file,
  });
  let payload = null;
  try {
    payload = await response.json();
  } catch (error) {
    payload = null;
  }
  return { response, payload };
}

// 确认 → 上传 → 按结果提示/展示错误；setBusy 只负责按钮忙碌态，异常由调用方 catch。
export async function runImportFile(def, file, reload, setBusy) {
  const keyLabel = def.key === "item" ? "商品编码" : "编码";
  const confirmed = await askConfirm(
    `将从「${file.name}」导入${def.title}。\n\n` +
      "· 导入前会自动备份数据库，备份失败则中止导入；\n" +
      "· 空单元格一律保持原值，已有记录的「启用」留空不会被改成启用；\n" +
      `· 按${keyLabel}匹配，已存在则更新，不存在则新增；\n` +
      "· 单次最多 5000 行、5MB，任何一行有错误都会整批拒绝。\n\n" +
      "确认开始导入？",
    { okText: "开始导入", cancelText: "取消" }
  );
  if (!confirmed) return;
  setBusy(true);
  try {
    const { response, payload } = await uploadImportFile(def, file);
    if (response.ok) {
      showNotice(
        `导入完成：新增 ${payload.inserted} 条，更新 ${payload.updated} 条；` +
          `导入前已备份为 ${payload.backup}。`
      );
      await reload();
      return;
    }
    if (payload && payload.errors && payload.errors.length) {
      await showImportErrors(def, payload);
      return;
    }
    throw new Error(
      payload && payload.message ? payload.message : "导入失败（HTTP " + response.status + "）"
    );
  } finally {
    setBusy(false);
  }
}
