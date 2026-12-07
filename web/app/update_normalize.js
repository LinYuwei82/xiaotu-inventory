/* app/update_normalize.js：更新状态归一与纯格式化辅助（无 DOM 依赖）。
 * 字段契约见 tests/update_web_normalize_test.mjs。
 */
  export function formatBytes(bytes) {
    const value = Number(bytes || 0);
    if (value < 1024) return value + " B";
    if (value < 1024 * 1024) return (value / 1024).toFixed(1) + " KB";
    if (value < 1024 * 1024 * 1024) return (value / 1024 / 1024).toFixed(1) + " MB";
    return (value / 1024 / 1024 / 1024).toFixed(2) + " GB";
  }

  // 强制升级原因文案：清单 mandatory_reason 与服务端 MIN_SUPPORTED 共用。
  export function mandatoryReasonText(reason) {
    const labels = {
      SECURITY: "安全漏洞修复",
      PROTOCOL: "协议不兼容",
      REGULATORY: "法规或税控要求",
      MIN_SUPPORTED: "低于服务端最低支持版本",
    };
    return labels[reason] || "";
  }

  // 强制是否已生效：未设期限 → 立即强制；设了期限 → 到期才强制（截止前可稍后）。
  // 期限解析失败按「已到期」处理，避免格式问题成为绕过手段；三端同一口径。
  export function mandatoryActive(status) {
    if (!status || !status.mandatory || !status.update_available) return false;
    const raw = status.pending_deadline || status.mandatory_deadline || "";
    if (!raw) return true;
    const at = Date.parse(raw);
    return !Number.isFinite(at) || Date.now() >= at;
  }

  // macOS v2 清单没有构建号（build 固定 0）：没有构建号时只显示版本号。
  export function versionWithBuild(version, build) {
    const text = version || "新版本";
    return build ? `${text}（构建 ${build}）` : text;
  }

  // P3 统一状态归一（方案 §2.4）：两壳都输出引擎统一 status_json
  // （mac 另带平台扩展键），这里归一成 renderNativeUpdate 期望的内部形状。
  // platform："macos" | "windows"（mac v2 清单无构建号，界面固定按 0 隐藏）。
  export function mapEngineLastResult(raw, hasPending) {
    if (!raw) return "";
    if (raw === "CHANNEL_MISMATCH" || raw === "PLATFORM_MISMATCH") return "NO_UPDATE";
    const available = [
      "DOWNLOAD_STARTED", "DOWNLOADED", "CANCELED", "VERIFY_FAILED",
      "INSTALL_FAILED", "MANUAL", "UPDATE_REQUIRED",
    ];
    if (available.includes(raw)) return "UPDATE_AVAILABLE";
    const failed = [
      "MANIFEST_JSON_INVALID", "MANIFEST_SIGNATURE_INVALID", "MANIFEST_INVALID",
      "MANIFEST_URL_EMPTY", "NO_TRANSPORT", "VERSION_INVALID",
      "MANIFEST_PLATFORM_MISSING", "MANIFEST_ARTIFACTS_MISSING",
    ];
    if (failed.includes(raw)) return "CHECK_FAILED";
    // 手动冷却已移除；此映射仅为兼容旧壳落盘的 last_result=COOLDOWN。
    if (raw === "COOLDOWN") return hasPending ? "UPDATE_AVAILABLE" : "NO_UPDATE";
    return raw;  // NO_UPDATE / UPDATE_AVAILABLE / SKIPPED / NOT_IN_ROLLOUT /
                 // OS_UNSUPPORTED / INCOMPATIBLE_* / CHECK_FAILED 等同名透传
  }
  export function normalizeUpdateStatus(raw, platform) {
    const s = raw || {};
    // 直通字段按「候选源值 → 缺省」声明，候选取首个真值，等价于原来的
    // `a || b || 缺省`，集中一处避免逐字段重复分支。
    const n = {};
    for (const [key, candidates, fallback] of [
      ["channel", [s.channel], "stable"],
      ["last_check_at", [s.last_check_epoch], 0],
      ["next_check_at", [s.next_check_epoch], 0],
      ["check_failures", [s.consecutive_failures], 0],
      ["manifest_version", [s.manifest_version, s.version], ""],
      ["pending_build", [s.manifest_build], 0],
      ["pending_size", [s.manifest_size, s.pending_size], 0],
      ["pending_deadline", [s.mandatory_deadline], ""],
      ["notes_url", [s.notes_url, s.release_notes_url], ""],
      ["reason", [s.mandatory_reason], ""],
      ["skipped_version", [s.skipped_version], ""],
      ["skip_until", [s.skip_until_epoch], 0],
      ["prefetch_bytes", [s.bytes_done], 0],
      ["prefetch_total", [s.bytes_total, s.manifest_size], 0],
      ["pending_path", [s.pending_path], ""],
      ["prefetch_version", [s.prefetch_version, s.manifest_version, s.version], ""],
      ["state", [s.state], "IDLE"],
      ["last_result", [s.last_result], ""],
      // mac 唯一在用的平台扩展键（sparkle/package）；win 无此键按 package 处理。
      ["install_engine", [s.install_engine], "package"],
    ]) {
      n[key] = candidates.find(Boolean) || fallback;
    }
    const updateAvailable = !!n.manifest_version;
    // prefetch_state 由 state 派生。引擎收缩为「检测 + 状态」后只产出
    // IDLE/CHECKING/UPDATE_AVAILABLE/FAILED；DOWNLOADING/DONE/INSTALLING
    // 由 Windows 壳的下载器合并进 statusJson（见 shell/win/update_downloader），
    // mac 安装走 Sparkle 无自研下载，恒为 idle。
    const derivedState = {
      DOWNLOADING: "running", DONE: "done", INSTALLING: "done",
    }[n.state] || "idle";
    let prefetchState = derivedState;
    if (n.state === "FAILED") {
      prefetchState = n.last_result === "CANCELED" ? "canceled" : "failed";
    }
    // pending_path 为空时 split/pop 仍得到空串，与原先的三元判断一致。
    const pendingBase = n.pending_path.split(/[\\/]/).pop();
    return {
      channel: n.channel, last_check_at: n.last_check_at,
      next_check_at: n.next_check_at, check_failures: n.check_failures,
      last_result: mapEngineLastResult(n.last_result, updateAvailable),
      update_available: updateAvailable, pending_version: n.manifest_version,
      pending_build: platform === "macos" ? 0 : n.pending_build,
      pending_size: n.pending_size, pending_deadline: n.pending_deadline,
      notes_url: n.notes_url, mandatory: !!s.mandatory && updateAvailable,
      reason: n.reason,
      auto_check: s.auto_check !== false, prefetch: s.prefetch !== false,
      skipped_version: n.skipped_version, skip_until: n.skip_until,
      prefetch_state: prefetchState, prefetch_bytes: n.prefetch_bytes,
      prefetch_total: n.prefetch_total, prefetch_version: n.prefetch_version,
      prefetch_file: pendingBase, install_engine: n.install_engine,
    };
  }

  // 把 Windows 壳的检查结果码映射成界面文案表的键
  export function mapWinCheckResult(code) {
    if (code === "UPDATE_AVAILABLE" || code === "NO_UPDATE") return code;
    if (code === "UPDATE_UNAVAILABLE") return "NOT_CONFIGURED";
    return "CHECK_FAILED";
  }

  // 只有这些码表示「检查结果」；壳在下载/安装时也会改写 last_result，
  // 不能让它把「检查结果」一栏覆盖成下载状态。
  export function isWinCheckResult(code) {
    return (
      code === "UPDATE_AVAILABLE" ||
      code === "NO_UPDATE" ||
      code === "NOT_CONFIGURED" ||
      code === "CHECK_FAILED"
    );
  }

  // 壳返回的失败码：统一按失败处理，否则前端会静默吞掉（点下载/安装没反应）。
  export function isWinFailureCode(code) {
    return /FAILED|INVALID|MISMATCH|PARSE_ERROR|UNAVAILABLE|NO_PENDING_UPDATE|OPEN_FAILED/.test(
      code || ""
    );
  }
  export function winFailureText(code) {
    const map = {
      NO_PENDING_UPDATE: "没有可用的更新包，请先点「检查更新」",
      OPEN_FAILED: "安装程序启动失败",
      DOWNLOAD_FAILED: "安装包下载失败",
      ALREADY_RUNNING: "下载已在进行中，请稍候",
      NOT_RUNNING: "当前没有进行中的下载",
      FETCH_FAILED: "清单获取失败",
      MANIFEST_INVALID: "清单内容不完整",
      SIGNATURE_INVALID: "清单签名校验失败",
    };
    return map[code] || code || "未知错误";
  }
  // 壳的失败 detail：预检/交接失败以 RELAYUP_<code>[:原因] 回传，映射成人话；
  // 其他 detail（引擎错误串等）原样返回，缺失时返回空串交给调用方兜底。
  function winFailureDetailText(detail) {
    const text = String(detail || "").trim();
    const match = /^RELAYUP_([A-Z0-9_]+)(?::([\s\S]*))?$/.exec(text);
    if (!match) return text;
    const labels = {
      READONLY: "目标目录不可写",
      USER_FILES: "目录里有不属于本程序的用户文件",
    };
    const label = labels[match[1]] || "更新器交接失败";
    // 壳内文案已含「目录不可写：」前缀，再去掉会和 label 重复。
    const reason = (match[2] || "").trim().replace(/^目录不可写(（[^）]*）)?[：:]\s*/, "");
    return reason ? `${label}：${reason}` : label;
  }
  // Windows 安装失败提示：detail 缺失时回落到 status.last_error；两者都没有时
  // 只显示错误码文案，不生成空括号。RELAYUP_* 不会以裸码出现在界面上。
  export function winInstallFailureText(code, detail, lastError) {
    const reason = winFailureDetailText(detail || lastError || "");
    return "无法启动安装流程：" + winFailureText(code) + (reason ? "（" + reason + "）" : "");
  }
  export function parseWebviewMessage(event) {
    let msg = event && event.data;
    if (typeof msg === "string") {
      try {
        msg = JSON.parse(msg);
      } catch (error) {
        return null;
      }
    }
    if (!msg || typeof msg !== "object") return null;
    // 兼容旧版壳：status 可能是 JSON 文本而不是对象。
    // 消息对象可能与其它监听器共享（例如 native_io 的 nativeIoResult），
    // 这里必须返回副本，不能原地改写 event.data.status。
    if (typeof msg.status === "string") {
      let status;
      try {
        status = JSON.parse(msg.status);
      } catch (error) {
        status = null;
      }
      msg = { ...msg, status };
    }
    return msg;
  }
