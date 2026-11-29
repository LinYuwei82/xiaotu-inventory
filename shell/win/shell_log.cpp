#include "shell_log.h"

#include <windows.h>

#include <cstdio>
#include <string>

#include "shell_paths.h"

// 版本与构建号由 CMakeLists.txt 注入（与更新引擎上报值同源）；
// 顶层构建时经 xiaotu_core 的 PUBLIC 定义传入，独立构建时经 xiaotu_core_updater。
#ifndef XIAOTU_VERSION
#define XIAOTU_VERSION "unknown"
#endif
#ifndef XIAOTU_BUILD_STR
#define XIAOTU_BUILD_STR "unknown"
#endif

namespace xiaotu::shell {
namespace {

constexpr wchar_t kBootLogFileName[] = L"shell-boot.log";
constexpr unsigned long long kBootLogMaxBytes = 256ull * 1024ull;
LARGE_INTEGER g_boot_t0 = {};
LARGE_INTEGER g_boot_freq = {};

std::wstring boot_log_path() {
  const std::wstring dir = app_data_dir();
  ensure_directory(dir);
  return dir + L"\\" + kBootLogFileName;
}

// 编译期宏是窄字符串，统一按 UTF-8 转宽，避免宽窄字面量拼接。
std::wstring widen_utf8(const char* s) {
  if (!s || !*s) return L"";
  const int len = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
  if (len <= 1) return L"";
  std::wstring out(static_cast<size_t>(len - 1), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s, -1, out.data(), len);
  return out;
}

// 超过上限就改名为 .1（覆盖旧 .1）：只留上一份，够定位问题又不占空间。
// 只在启动时检查，长驻进程单次启动的日志不会无限增长。
void rotate_if_needed(const std::wstring& path) {
  WIN32_FILE_ATTRIBUTE_DATA attr{};
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attr)) return;
  const unsigned long long size =
      (static_cast<unsigned long long>(attr.nFileSizeHigh) << 32) | attr.nFileSizeLow;
  if (size <= kBootLogMaxBytes) return;
  MoveFileExW(path.c_str(), (path + L".1").c_str(), MOVEFILE_REPLACE_EXISTING);
}

}  // namespace

void boot_log_init() {
  QueryPerformanceFrequency(&g_boot_freq);
  QueryPerformanceCounter(&g_boot_t0);

  const std::wstring path = boot_log_path();
  rotate_if_needed(path);

  SYSTEMTIME st{};
  GetLocalTime(&st);
  wchar_t stamp[32] = {};
  swprintf_s(stamp, L"%04u-%02u-%02u %02u:%02u:%02u", st.wYear, st.wMonth, st.wDay,
             st.wHour, st.wMinute, st.wSecond);

  FILE* file = nullptr;
  if (_wfopen_s(&file, path.c_str(), L"a, ccs=UTF-8") != 0 || file == nullptr) return;
  fwprintf(file, L"--- %s shell boot version=%s build=%s pid=%lu ---\n", stamp,
           widen_utf8(XIAOTU_VERSION).c_str(), widen_utf8(XIAOTU_BUILD_STR).c_str(),
           static_cast<unsigned long>(GetCurrentProcessId()));
  fclose(file);
}

void boot_log(const wchar_t* stage) {
  if (g_boot_t0.QuadPart == 0 || !stage) return;
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  const long long freq = g_boot_freq.QuadPart ? g_boot_freq.QuadPart : 1;
  const long long ms = static_cast<long long>((now.QuadPart - g_boot_t0.QuadPart) * 1000 / freq);

  FILE* file = nullptr;
  if (_wfopen_s(&file, boot_log_path().c_str(), L"a, ccs=UTF-8") != 0 || file == nullptr) {
    return;
  }
  fwprintf(file, L"%lldms %s\n", ms, stage);
  fclose(file);
}

}  // namespace xiaotu::shell
