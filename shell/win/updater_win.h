// 小兔进销存 Windows 桌面壳 —— 自动更新桥接层（引擎「检测 + 状态」+ 壳自管下载安装）
//
// 架构（引擎收缩为检测/调度/持久化，见 core/update_engine）：
//   1. 平台端口：WinHTTP 拉清单（WinTransport）/ 系统时钟 / updater_win.json
//      存储（含旧格式一次性迁移）；
//   2. 下载-校验编排归壳：ShellDownloader（update_downloader）分块下载 +
//      .part 原子改名 + SHA256 校验 + 进度节流落盘 updater_download.json；
//   3. 安装分流在壳：shell/shell-tree → relayup 交接（relayup 自己下载）；
//      zip → explorer 手动覆盖；setup.exe → Inno 静默（run_install_flow）；
//   4. 桥方法 → 引擎调用 + 旧返回码映射（对外签名与返回码不变）；
//   5. statusJson = 引擎 status_json ⊕ 下载状态补丁（state 的 DOWNLOADING/DONE
//      与 bytes_*/pending_* 由壳补齐，前端契约不变）。
//
//   shell/win/main.cpp 通过 ICoreWebView2::AddHostObjectToScript 把 UpdaterWin 暴露给前端，
//   前端 JS 用 window.chrome.webview.hostObjects.updater_win.checkNow() 等调用。
//
// 依赖（全是系统自带或仓库已有，零新增第三方）：
//   - WinHTTP (winhttp.lib) —— HTTP GET
//   - BCrypt  (bcrypt.lib)  —— SHA256 计算
//   - OpenSSL (XIAOTU_HAS_OPENSSL=1) —— Ed25519 验签（随 core 一起链接）

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace xiaotu::updater {

// 异步回调：实现侧（main.cpp 的 BindCompletion）用 PostMessage 封送到 UI 线程，
// 因此引擎/下载/安装线程都可以安全触发；回调内部绝不再直接调用 WebView2。
using Completion = std::function<void(const std::string& code, const std::string& detail)>;

class UpdaterWin {
 public:
  static UpdaterWin& instance();

  // 初始化：manifest_url 为空时更新功能关闭
  void start(const std::string& manifest_url, const std::string& channel);

  // 立即检查一次（绕过 24h 定时，遵守暂停与跳过）。后台执行，立即返回。
  void checkNow(Completion cb);

  // 下载待更新安装包（后台线程，回调经 PostMessage 封送到 UI 线程）
  void downloadUpdate(Completion cb);

  // 安装：后台校验 → 静默跑 setup（带 /LOG）→ 回调 STARTED/MANUAL 后由壳关窗。
  // 校验与拉起都在后台线程，不阻塞 UI；立即返回。
  void installUpdate(Completion cb);

  // 取消后台下载
  void cancelPrefetch(Completion cb);

  // 更新总开关与后台预下载开关
  void setOptions(bool auto_check, bool prefetch, Completion cb);

  // 强制升级握手：读服务端 /api/health 的 min_supported_version
  void checkMinSupportedVersion(Completion cb);

  // 协助器安装结果（重启后前端拉一次）：合并 apply-state.json 与
  // install-result.json，返回 {"apply":{...}|null, "result":{...}|null,
  // "interrupted":bool}。
  std::string installResultJson() const;
  // 展示过结果后删除两份文件（一次性提示，不重放）。
  void ackInstallResult();

  // JSON 序列化（给前端直接读；引擎 status_json + 旧键适配）
  std::string statusJson() const;

 private:
  UpdaterWin();
  ~UpdaterWin();

  // 启动 30 秒后首次自动检查，之后 24h±2h（失败按 check_retry_delay 退避）
  void autoCheckLoop();

  // 检查主体：在后台线程同步跑引擎 check + 预取，结果交给 cb。
  void doCheck(const Completion& cb);

  // 下载线程结果回调；download_running_ 在回调前清除，保持原顺序。
  void downloadWorker(const Completion& cb, const std::string& url,
                      const std::string& sha, std::int64_t size);

  // 安装主体：等预取 → 需要本地包的通道补下载（带规则 2 等价复核）→ 分流安装。
  void installWorker(const Completion& cb);

  // 安装分流（编排已从引擎 IInstaller 移到壳）：shell/shell-tree → relayup 交接
  // （relayup 自己下载）；zip → explorer 手动覆盖；setup.exe → Inno 静默。
  // pkg_path 为空表示 relayup 通道（不需要本地包）。
  void run_install_flow(const Completion& cb, const std::string& role,
                        const std::wstring& pkg_path, const std::string& version,
                        std::int64_t build);

  // 平台端口 + 引擎（定义在 cpp，见 §5.1）
  struct Impl;
  std::unique_ptr<Impl> impl_;

  std::string manifest_url_;  // url_mutex_ 保护
  mutable std::mutex url_mutex_;

  std::thread auto_check_thread_;
  std::atomic<bool> auto_check_stop_{false};

  // check/download/install 三个线程的 std::thread 对象会被 UI 线程与后台线程
  // 同时 join/赋值，必须串行化；_running 标志用于拒绝并发的第二次触发。
  std::mutex thread_mutex_;
  std::thread check_thread_;
  std::atomic<bool> check_running_{false};

  std::thread download_thread_;
  std::atomic<bool> download_running_{false};

  std::thread install_thread_;
  std::atomic<bool> install_running_{false};
};

}  // namespace xiaotu::updater
