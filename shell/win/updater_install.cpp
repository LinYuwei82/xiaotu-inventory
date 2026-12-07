#include "updater_win_internal.h"

#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

#include "host_contract.h"
#include "shell_paths.h"
#include "update_guard.h"
#include "updater_support.h"
#include "xiaotu/log.h"
#include "xiaotu/update.h"

namespace xiaotu::updater {
namespace {

void write_launch_marker(const std::string& version, std::int64_t build) {
  // 拉起前落盘本次安装标记：setup 会把本进程 taskkill 掉，只有这份文件
  // 能让下一次启动判断「装成没装成」，失败时还能带上 Inno 日志尾部。
  nlohmann::json marker = {
      {"target_version", version},
      {"target_build", build},
      {"started_epoch", epochNow()},
  };
  FILE* file = nullptr;
  const std::wstring path = xiaotu::shell::app_data_dir() + L"\\update-launch.json";
  if (_wfopen_s(&file, path.c_str(), L"wb") == 0 && file) {
    const std::string text = marker.dump();
    fwrite(text.data(), 1, text.size(), file);
    fclose(file);
  }
}

bool create_setup_process(const std::wstring& pkg_path, const std::wstring& log_path,
                          PROCESS_INFORMATION* process, DWORD* launch_error) {
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  // /LOG 是排错的关键：以前 /SUPPRESSMSGBOXES 会把安装器的错误框一起吞掉，
  // 失败后既没有日志也没有提示，只能看到「窗口消失」。
  const std::wstring command =
      quoteArg(pkg_path) +
      L" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS /RELAUNCH=1 /LOG=" +
      quoteArg(log_path);
  std::vector<wchar_t> buffer(command.begin(), command.end());
  buffer.push_back(L'\0');
  if (!CreateProcessW(pkg_path.c_str(), buffer.data(), nullptr, nullptr, FALSE,
                      CREATE_BREAKAWAY_FROM_JOB, nullptr, nullptr, &si, process)) {
    *launch_error = GetLastError();
    return false;
  }
  return true;
}

// 返回 true 表示日志出现（STARTED），false 表示进程提前退出；exit_code
// 仅在 false 且确实取到退出码时有效。等待顺序与旧实现一致：先查日志，再查进程。
bool wait_for_setup(const std::wstring& log_path, const PROCESS_INFORMATION& process,
                    DWORD* exit_code) {
  bool exited = false;
  for (int waited = 0; waited < 8000; waited += 200) {
    if (GetFileAttributesW(log_path.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    if (WaitForSingleObject(process.hProcess, 200) == WAIT_OBJECT_0) {
      exited = true;
      GetExitCodeProcess(process.hProcess, exit_code);
      break;
    }
  }
  return !exited;
}

void run_relayup(const xiaotu::shell::ShellRelayupConfig& config, bool relayup_ok,
                 bool tree_role,
                 const std::string& version, std::int64_t build, const Completion& cb) {
  if (!relayup_ok) {
    if (cb) cb("OPEN_FAILED", "RELAYUP_UNAVAILABLE");
    return;
  }
  log_info(tree_role ? "更新：绿色版整树更新，交给 relayup（archive 模式）"
                     : "更新：壳单文件更新，交给 relayup（file 模式）");
  const auto outcome = xiaotu::shell::shell_relayup_run_update(
      config, current_product_version(), static_cast<int>(current_build_number()), tree_role);
  if (outcome.ok) {
    // 交接前落标记：更新器若没能拉起新壳，下次启动或看门狗据此提示手动安装。
    xiaotu::shell::write_update_handoff(current_product_version(),
                                        static_cast<int>(current_build_number()), version,
                                        static_cast<int>(build));
    log_info("更新：安装流程已启动 code=STARTED");
    if (cb) cb(xiaotu::host::kCodeStarted, "");
    return;
  }
  log_warn("更新：relayup 交接失败 " + outcome.code + " " + outcome.message);
  // 新流程整树包不在本地预下载，预检失败（目录不可写 / 有用户文件）无法再
  // 「打开更新包目录手动覆盖」，透传错误码由前端提示手动更新。
  if (cb)
    cb(xiaotu::host::kCodeOpenFailed,
       xiaotu::host::relayup_failure_detail(outcome.code, outcome.message));
}

void run_inno_setup(const std::wstring& pkg_path, const std::string& version,
                    std::int64_t build, const Completion& cb) {
  const std::wstring logs_dir = xiaotu::shell::app_data_dir() + L"\\logs";
  CreateDirectoryW(logs_dir.c_str(), nullptr);
  const std::wstring log_path = logs_dir + L"\\update-setup.log";
  // 旧日志先删：下面用「日志文件是否出现」判断 Inno 是否真的跑起来了，
  // 残留的旧文件会造成误判。
  _wremove(log_path.c_str());
  write_launch_marker(version, build);

  PROCESS_INFORMATION process{};
  DWORD launch_error = 0;
  if (!create_setup_process(pkg_path, log_path, &process, &launch_error)) {
    log_warn("更新：启动安装程序失败 SETUP_LAUNCH_FAILED=" + std::to_string(launch_error));
    if (cb) cb("OPEN_FAILED", "SETUP_LAUNCH_FAILED=" + std::to_string(launch_error));
    return;
  }

  // 确认 Inno 真的启动（日志出现）再返回 STARTED；进程一创建就退出的坏包/
  // 被杀软拦截不应该表现成「点安装就闪退」。最多等 8 秒。
  DWORD exit_code = 0;
  const bool started = wait_for_setup(log_path, process, &exit_code);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  if (!started) {
    if (cb) cb("OPEN_FAILED", "SETUP_EXITED_EARLY=" + std::to_string(exit_code));
    return;
  }
  log_info("更新：安装流程已启动 code=STARTED");
  if (cb) cb(xiaotu::host::kCodeStarted, "");
}

bool relayup_channel(const std::string& role, const std::wstring& pkg_path,
                     bool* tree_role) {
  *tree_role = role == "shell-tree" ||
               (!pkg_path.empty() && isShellTreePackagePath(pkg_path));
  const bool file_role = role == "shell" ||
                         (!*tree_role && !pkg_path.empty() && isShellPackagePath(pkg_path));
  return *tree_role || file_role;
}

bool is_zip_path(const std::wstring& path) {
  return path.size() >= 4 &&
         _wcsicmp(path.c_str() + path.size() - 4, L".zip") == 0;
}

void run_portable_zip(const std::wstring& pkg_path, const Completion& cb) {
  // 绿色版手动通道：只打开目录并选中 zip，不做自动替换（避免重新引入协助器）。
  if (!revealInExplorer(pkg_path)) {
    if (cb) cb("OPEN_FAILED", "OPEN_FAILED");
    return;
  }
  log_info("更新：安装流程已启动 code=MANUAL");
  if (cb) cb(xiaotu::host::kCodeManual, "");
}

}  // namespace

void UpdaterWin::run_install_flow(const Completion& cb, const std::string& role,
                                  const std::wstring& pkg_path, const std::string& version,
                                  std::int64_t build) {
  bool tree_role = false;
  if (relayup_channel(role, pkg_path, &tree_role)) {
    run_relayup(impl_->relayup_cfg, impl_->relayup_ok, tree_role, version, build, cb);
    return;
  }

  if (is_zip_path(pkg_path)) {
    run_portable_zip(pkg_path, cb);
    return;
  }
  if (pkg_path.empty() ||
      GetFileAttributesW(pkg_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
    if (cb) cb(xiaotu::host::kCodeNoPendingUpdate, "PENDING_MISSING");
    return;
  }
  // 安装版：静默安装，替换+重启交给 Inno。
  // 用 CreateProcessW 而非 ShellExecuteW：同步可判定（失败带真实
  // GetLastError 诊断码），且加 CREATE_BREAKAWAY_FROM_JOB 防御壳被
  // 外部 job 包裹时 setup 遭连坐（main.cpp job 侧已开 BREAKAWAY_OK）。
  // 本 setup 为 PrivilegesRequired=lowest，无需 UAC 提升，可直接启动。
  run_inno_setup(pkg_path, version, build, cb);
}

}  // namespace xiaotu::updater
