#pragma once

// relayup 壳更新的兜底：
//   - 交接前写 update-handoff.json，记录本次要更新的目标版本；
//   - 交接时拉起独立看门狗；若更新器替换后没能拉起任何壳（例如 relayup
//     在非 ASCII 安装路径下 spawn 失败），看门狗超时后用本机 exe 重新打开，
//     并带 --update-failed-guide 让界面给出“请手动安装”的引导；
//   - 下次启动若发现标记仍在且版本没变，也会给出同样的引导。
// 这些路径全部使用宽字符 Win32 API，避免中文安装目录再次触发同类问题。

#include <string>

#include <windows.h>

namespace xiaotu::shell {

// 交接前写标记。返回 false 表示写盘失败（不阻断交接，只丢兜底）。
bool write_update_handoff(const std::string& from_version, int from_build,
                          const std::string& to_version, int to_build);

// 已升到目标 build（或更高）说明更新完成，清理标记。
void clear_update_handoff_if_applied(int current_build);

// 启动后调用：标记仍在、已超时且版本未变时弹出手动安装引导。
// force=true 用于看门狗拉起时立即提示。返回是否真的弹了。
bool prompt_manual_install_if_needed(HWND owner, bool force);

// 看门狗模式入口：等 parent_pid 退出，再等新壳出现；超时则重新打开 exe。
bool run_update_watchdog(const std::wstring& exe_path, DWORD parent_pid);

// 交接时拉起看门狗（独立进程，不占单实例互斥体）。
bool start_update_watchdog(DWORD parent_pid, std::wstring* error);

}  // namespace xiaotu::shell
