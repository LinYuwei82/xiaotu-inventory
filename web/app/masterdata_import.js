/* app/masterdata_import.js：通用 CRUD 的模板下载、Excel/CSV 导出入口与文件选择。
 * 由 masterdata.js 拆出；上传与错误清单见 masterdata_import_actions.js。
 */
import { can, showNotice } from "./core_state.js";
import { downloadCsv, downloadXlsx } from "./core_export.js";
import { base64ToBytes, isNativeIoBridgeAvailable, openFile } from "./native_io.js";
import { bindDownloadButton, runImportFile } from "./masterdata_import_actions.js";

export function importExportButtons(def) {
  const io = def.importable ? def.permissions || {} : null;
  if (!io) return "";
  return `${can(io.read) ? `<button class="btn" data-role="template">下载模板</button>
          <button class="btn" data-role="export-xlsx">导出 Excel</button>
          <button class="btn" data-role="export-csv">导出 CSV</button>` : ""}
        ${can(io.write) ? `<button class="btn" data-role="import">导入</button>` : ""}`;
}

export function bindImportExport(ctx) {
  const def = ctx.def;
  const mount = ctx.mount;

  bindDownloadButton(mount, "template", () => downloadXlsx(def.api + "/template"));
  bindDownloadButton(mount, "export-xlsx", () => downloadXlsx(def.api + "/export?format=xlsx"));
  bindDownloadButton(mount, "export-csv", () => downloadCsv(def.api + "/export?format=csv"));

  const importButton = mount.querySelector('[data-role="import"]');
  if (!importButton) return;
  const fileInput = document.createElement("input");
  fileInput.type = "file";
  fileInput.accept = ".xlsx";
  fileInput.hidden = true;
  mount.append(fileInput);

  importButton.addEventListener("click", async () => {
    // 桌面壳（Windows WebView2 / macOS WKWebView）：走原生异步打开桥
    if (isNativeIoBridgeAvailable()) {
      try {
        const result = await openFile("Excel 文件", "*.xlsx");
        if (!result) return;  // 用户取消
        // base64 → Blob → File（保留原文件名）
        const file = new File([base64ToBytes(result.base64)], result.name, {
          type: "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet",
        });
        await runImportFile(def, file, ctx.reload, importBusy(importButton));
      } catch (error) {
        showNotice(error.message, "error");
      }
      return;
    }
    fileInput.value = "";
    fileInput.click();
  });
  fileInput.addEventListener("change", async () => {
    const file = fileInput.files && fileInput.files[0];
    if (!file) return;
    try {
      await runImportFile(def, file, ctx.reload, importBusy(importButton));
    } catch (error) {
      showNotice(error.message, "error");
    }
  });
}

// 导入期间的按钮文案与禁用态，与拆分前一致。
function importBusy(importButton) {
  return (busy) => {
    importButton.disabled = busy;
    importButton.textContent = busy ? "导入中…" : "导入";
  };
}
