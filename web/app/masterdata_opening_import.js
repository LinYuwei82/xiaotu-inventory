/* app/masterdata_opening_import.js：期初 Excel 文件选择、上传与错误展示。 */
import { API_BASE, showNotice, state } from "./core_state.js";
import { askAlert, askConfirm } from "./core_dialog.js";
import { downloadXlsx } from "./core_export.js";
import { base64ToBytes, isNativeIoBridgeAvailable, openFile } from "./native_io.js";

const XLSX_MIME = "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet";

async function importConfirmed(file) {
  return askConfirm(
    `将从「${file.name}」导入期初。\n\n` +
      "· 导入前会自动备份数据库，备份失败则中止；\n" +
      "· 整批校验，任何一行有错误都不会写入；\n" +
      "· 库存期初会生成「其他入库 + 期初」并直接审核。\n\n确认开始导入？",
    { okText: "开始导入", cancelText: "取消" }
  );
}

async function readJson(response) {
  try {
    return await response.json();
  } catch (error) {
    return null;
  }
}

async function showImportErrors(payload, response) {
  if (payload && payload.errors && payload.errors.length) {
    const lines = payload.errors
      .slice(0, 100)
      .map((item) => `第 ${item.row} 行 · ${item.column}：${item.reason}`);
    await askAlert(payload.message + "\n\n" + lines.join("\n"));
    return;
  }
  throw new Error(
    payload && payload.message ? payload.message : "导入失败（HTTP " + response.status + "）"
  );
}

async function uploadOpeningFile(kind, file, reload) {
  const headers = {
    "Content-Type": XLSX_MIME,
    "X-File-Name": encodeURIComponent(file.name),
  };
  if (state.csrf) headers["X-CSRF-Token"] = state.csrf;
  const response = await fetch(API_BASE + "/api/openings/" + kind + "/import", {
    method: "POST",
    credentials: "include",
    headers,
    body: file,
  });
  const payload = await readJson(response);
  if (!response.ok) {
    await showImportErrors(payload, response);
    return;
  }
  const docs = (payload.doc_nos || []).join("、");
  showNotice(
    `导入完成：写入 ${payload.inserted} 条；导入前已备份为 ${payload.backup}。` +
      (docs ? "期初单据：" + docs : "")
  );
  await reload();
}

export async function runOpeningImport(kind, file, reload) {
  if (!(await importConfirmed(file))) return;
  try {
    await uploadOpeningFile(kind, file, reload);
  } catch (error) {
    showNotice(error.message, "error");
  }
}

async function chooseNativeFile() {
  const result = await openFile("Excel 文件", "*.xlsx");
  if (!result) return null;
  return new File([base64ToBytes(result.base64)], result.name, { type: XLSX_MIME });
}

function chooseBrowserFile(mount) {
  return new Promise((resolve) => {
    const fileInput = document.createElement("input");
    fileInput.type = "file";
    fileInput.accept = ".xlsx";
    fileInput.hidden = true;
    mount.append(fileInput);
    fileInput.addEventListener("change", async () => {
      const file = fileInput.files && fileInput.files[0];
      fileInput.remove();
      resolve(file || null);
    });
    fileInput.click();
  });
}

export async function selectOpeningFile(mount) {
  if (!isNativeIoBridgeAvailable()) return chooseBrowserFile(mount);
  try {
    return await chooseNativeFile();
  } catch (error) {
    showNotice(error.message, "error");
    return null;
  }
}

export async function downloadOpeningTemplate(kind) {
  await downloadXlsx("/api/openings/" + kind + "/template");
}
