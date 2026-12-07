/* app/update_install_result.js：Windows 更新重启后的一次性安装结果提示。
 * 由 update_bridge.js 拆出；兼容旧版协助器留下的 apply-state.json / install-result.json。
 */
import { showNotice } from "./core_state.js";

// 启动进入主界面后取一次，按成功/失败/被中断提示用户，随后 ackInstallResult 删文件，
// 不再重复弹。返回 true 表示已经消费该结果（调用方据此决定是否 ack）。
export function reportInstallResult(data, statusCache) {
  if (!data || typeof data !== "object") return false;
  if (data.interrupted) return reportInterrupted();
  if (data.result) return reportFinished(data.result);
  if (data.launch) return reportLaunch(data, statusCache);
  return false;
}

function reportInterrupted() {
  showNotice("上次更新安装被中断，当前仍是旧版本；可在「设置 → 软件更新」中重试", "warn");
  return true;
}

function reportFinished(result) {
  const unchanged =
    !!result.version_before &&
    !!result.version_after &&
    result.version_after === result.version_before;
  const failed = !!result.error || Number(result.exit_code) !== 0 || unchanged;
  if (failed) {
    showNotice("更新安装失败，当前仍是旧版本；可在「设置 → 软件更新」中重试", "error");
  } else {
    showNotice(`更新成功，当前版本 ${result.version_after || ""}`, "ok");
  }
  return true;
}

function reportLaunch(data, statusCache) {
  // 新壳：拉起 setup 前落盘的目标版本 vs 本次实际版本，判断装成没装成。
  const currentVersion = data.current_version || "";
  const targetVersion = data.launch.target_version || "";
  if (targetVersion && currentVersion === targetVersion) {
    showNotice(`更新成功，当前版本 ${currentVersion}`, "ok");
    return true;
  }
  const tailLines = String(data.launch.setup_log_tail || "")
    .split(/\r?\n/)
    .filter((line) => line.trim())
    .slice(-3)
    .join(" ");
  const reason = (statusCache && statusCache.last_error) || "";
  showNotice(
    `上次更新没有完成（当前 ${currentVersion || "未知版本"}，目标 ${
      targetVersion || "未知版本"
    }）${tailLines ? "；安装日志：" + tailLines : ""}${
      reason ? "；原因：" + reason : ""
    }`,
    "error"
  );
  return true;
}
