#include "update_guard.h"

#include <shellapi.h>
#include <tlhelp32.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>

#include "nlohmann/json.hpp"
#include "shell_paths.h"
#include "xiaotu/log.h"
#include "xiaotu/update.h"

namespace xiaotu::shell {
namespace {

constexpr wchar_t kHandoffFile[] = L"update-handoff.json";
constexpr wchar_t kGuideFlag[] = L"--update-failed-guide";
constexpr wchar_t kWatchdogFlag[] = L"--update-watchdog";
// 交接后等新壳出现的上限；可用环境变量覆盖，便于在真机做故障演练。
constexpr DWORD kDefaultWatchdogWaitMs = 120000;

std::int64_t now_epoch_seconds() {
  return std::chrono::duration_cast<std::chrono::seconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

std::wstring handoff_path() { return app_data_dir() + L"\\" + kHandoffFile; }

struct Handoff {
  bool valid = false;
  std::string from_version;
  int from_build = 0;
  std::string to_version;
  int to_build = 0;
  std::int64_t started_epoch = 0;
};

Handoff read_handoff() {
  Handoff h;
  std::ifstream in(std::filesystem::path(handoff_path()), std::ios::binary);
  if (!in) return h;
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (text.empty()) return h;
  auto j = nlohmann::json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object()) return h;
  h.valid = true;
  h.from_version = j.value("from_version", "");
  h.from_build = j.value("from_build", 0);
  h.to_version = j.value("to_version", "");
  h.to_build = j.value("to_build", 0);
  h.started_epoch = j.value("started_epoch", static_cast<std::int64_t>(0));
  return h;
}

bool any_other_shell_process(DWORD self_pid, DWORD ignored_pid) {
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return false;
  PROCESSENTRY32W entry{};
  entry.dwSize = sizeof(entry);
  bool found = false;
  if (Process32FirstW(snap, &entry)) {
    do {
      if (entry.th32ProcessID == self_pid || entry.th32ProcessID == ignored_pid) continue;
      if (_wcsicmp(entry.szExeFile, L"xiaotu-shell.exe") == 0) {
        found = true;
        break;
      }
    } while (Process32NextW(snap, &entry));
  }
  CloseHandle(snap);
  return found;
}

DWORD watchdog_wait_ms() {
  wchar_t buf[32]{};
  const DWORD n = GetEnvironmentVariableW(L"XIAOTU_SHELL_UPDATE_WATCHDOG_MS", buf, 32);
  if (n > 0 && n < 32) {
    const long long value = _wtoi64(buf);
    if (value >= 5000 && value <= 600000) return static_cast<DWORD>(value);
  }
  return kDefaultWatchdogWaitMs;
}

}  // namespace

bool write_update_handoff(const std::string& from_version, int from_build,
                          const std::string& to_version, int to_build) {
  nlohmann::json j = {
      {"from_version", from_version},
      {"from_build", from_build},
      {"to_version", to_version},
      {"to_build", to_build},
      {"started_epoch", now_epoch_seconds()},
      {"mode", "relayup"},
  };
  std::ofstream out(std::filesystem::path(handoff_path()),
                    std::ios::binary | std::ios::trunc);
  if (!out) {
    log_warn("更新兜底：写入 update-handoff.json 失败");
    return false;
  }
  const std::string text = j.dump();
  out.write(text.data(), static_cast<std::streamsize>(text.size()));
  return out.good();
}

void clear_update_handoff_if_applied(int current_build) {
  const Handoff h = read_handoff();
  if (!h.valid) return;
  if (current_build >= h.to_build) {
    DeleteFileW(handoff_path().c_str());
  }
}

bool prompt_manual_install_if_needed(HWND owner, bool force) {
  const Handoff h = read_handoff();
  if (!h.valid) return false;
  const int current = static_cast<int>(current_build_number());
  // 已经更新到目标版本（或用户手动装了更新版本）：静默清标记。
  if (current >= h.to_build) {
    DeleteFileW(handoff_path().c_str());
    return false;
  }
  const std::int64_t age = now_epoch_seconds() - h.started_epoch;
  // 只防刚写标记的瞬间误弹；更新器回滚后重新拉起旧壳时也应立刻给出引导。
  if (!force && age < 5) return false;

  const std::string current_version = current_product_version();
  // 版本号与 build 均为 ASCII，逐字节扩大即可。
  const std::wstring current_wide(current_version.begin(), current_version.end());
  const std::wstring target_wide(h.to_version.begin(), h.to_version.end());
  std::wstring body;
  body += L"上次自动更新未能完成。\n\n";
  body += L"当前版本：v" + current_wide + L"（build " + std::to_wstring(current) + L"）\n";
  body += L"目标版本：v" + target_wide + L"（build " + std::to_wstring(h.to_build) + L"）\n\n";
  body +=
      L"更新器在替换文件后没能重新拉起程序，已自动回滚，数据不受影响。\n"
      L"这通常发生在安装目录包含中文等非 ASCII 字符时。\n\n"
      L"请手动完成这次更新：\n"
      L"1. 退出本程序；\n"
      L"2. 运行新的安装包（绿色版则解压覆盖程序目录）；\n"
      L"3. 重新启动，在「系统 → 关于」里确认版本已更新。\n\n"
      L"是否现在打开下载页？";

  log_warn("更新兜底：检测到未完成的更新，当前 build=" + std::to_string(current) +
           " 目标 build=" + std::to_string(h.to_build));
  const int choice = MessageBoxW(owner, body.c_str(), L"小兔进销存 - 更新未完成",
                                 MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON1);
  if (choice == IDYES) {
    ShellExecuteW(nullptr, L"open",
                  L"https://github.com/LinYuwei82/xiaotu-inventory/releases",
                  nullptr, nullptr, SW_SHOWNORMAL);
  }
  // 只提示一次；用户已看到手动步骤。
  DeleteFileW(handoff_path().c_str());
  return true;
}

bool run_update_watchdog(const std::wstring& exe_path, DWORD parent_pid) {
  log_info("更新看门狗：启动，等待旧壳退出 pid=" + std::to_string(parent_pid));
  if (parent_pid != 0) {
    HANDLE parent = OpenProcess(SYNCHRONIZE, FALSE, parent_pid);
    if (parent) {
      WaitForSingleObject(parent, 600000);
      CloseHandle(parent);
    }
  }

  const DWORD wait_ms = watchdog_wait_ms();
  const DWORD step_ms = 1000;
  int running_streak = 0;
  for (DWORD waited = 0; waited < wait_ms; waited += step_ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(step_ms));
    if (any_other_shell_process(GetCurrentProcessId(), 0)) {
      // 新壳可能刚起来就崩；连续 3 秒都在才认为真的回来了。
      if (++running_streak >= 3) {
        log_info("更新看门狗：新壳已稳定运行，退出");
        return true;
      }
    } else {
      running_streak = 0;
    }
    if (!std::filesystem::exists(std::filesystem::path(handoff_path()))) {
      log_info("更新看门狗：交接标记已清理，退出");
      return true;
    }
  }

  // 超时仍没有任何壳在跑：用本机 exe 重新打开，并让界面给出手动安装引导。
  log_warn("更新看门狗：等待 " + std::to_string(wait_ms) +
           "ms 仍无壳进程，重新打开旧版本并提示手动安装");
  std::wstring dir = exe_path;
  const auto slash = dir.find_last_of(L"\\/");
  if (slash != std::wstring::npos) dir.resize(slash);
  std::wstring cmd = L"\"" + exe_path + L"\" " + kGuideFlag;
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(exe_path.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                      CREATE_UNICODE_ENVIRONMENT | DETACHED_PROCESS, nullptr,
                      dir.empty() ? nullptr : dir.c_str(), &si, &pi)) {
    log_error("更新看门狗：重新打开失败，GetLastError=" +
              std::to_string(static_cast<unsigned long>(GetLastError())));
    return false;
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  log_info("更新看门狗：已重新打开，等待用户手动安装");
  return true;
}

bool start_update_watchdog(DWORD parent_pid, std::wstring* error) {
  const std::wstring exe = exe_directory() + L"\\xiaotu-shell.exe";
  if (!std::filesystem::exists(std::filesystem::path(exe))) {
    if (error) *error = L"看门狗 exe 不存在";
    return false;
  }
  std::wstring cmd = L"\"" + exe + L"\" " + kWatchdogFlag + L" " +
                     std::to_wstring(parent_pid);
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  // 不能用安装根当工作目录：看门狗会活到新壳就绪，若它持有安装根 CWD，
  // relayup 整树更新时把安装根 rename 到事务目录会因目录被占用而失败。
  // 这里用数据目录（必定存在且可写，也不在安装根内）。
  const std::wstring dir = app_data_dir();
  if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                      CREATE_UNICODE_ENVIRONMENT | DETACHED_PROCESS, nullptr, dir.c_str(),
                      &si, &pi)) {
    const DWORD code = GetLastError();
    if (error) *error = L"CreateProcess 失败，GetLastError=" + std::to_wstring(code);
    return false;
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
}

}  // namespace xiaotu::shell
