#pragma once

#include <cstdint>
#include <string>

#include <windows.h>

namespace xiaotu::updater {

std::wstring downloadDir();

// 安装版/绿色版判定：卸载键、unins000.exe 与当前目录共同判断。
bool isInstalledEdition();

// 读整个 UTF-8 文件；失败或空文件返回空串。
std::string readFileUtf8(const std::wstring& path);

// 读文件末尾 max_bytes 字节（Inno 日志尾部）。
std::string readTailUtf8(const std::wstring& path, long max_bytes);

std::string generateUuid();
std::int64_t epochNow();

bool isShellPackagePath(const std::wstring& path);
bool isShellTreePackagePath(const std::wstring& path);
bool revealInExplorer(const std::wstring& path);

// 命令行参数加双引号；内部引号按 Windows 规则翻倍。
std::wstring quoteArg(const std::wstring& arg);

}  // namespace xiaotu::updater
