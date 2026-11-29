#pragma once

// Windows 壳的路径与目录工具：exe 所在目录、应用数据目录、递归建目录。
// 从 main.cpp / updater_win.cpp 里收敛出来，避免两处各写一份后漂移
// （应用数据目录的应用标识来自 shell/common/host_contract.h）。

#include <string>

namespace xiaotu::shell {

// 当前进程 exe 所在目录；失败返回空串。
std::wstring exe_directory();

// 应用数据目录：%LOCALAPPDATA%\<kWinAppDirName>；LOCALAPPDATA 缺失时退回 exe 目录。
std::wstring app_data_dir();

// 逐级创建目录；已存在或失败都静默（调用方按后续读写结果判断）。
void ensure_directory(const std::wstring& dir);

}  // namespace xiaotu::shell
