#include "shell_log.h"

#include <windows.h>

#include <cstdio>
#include <string>

#include "shell_paths.h"

namespace xiaotu::shell {
namespace {

constexpr wchar_t kBootLogFileName[] = L"shell-boot.log";
LARGE_INTEGER g_boot_t0 = {};
LARGE_INTEGER g_boot_freq = {};

}  // namespace

void boot_log_init() {
  QueryPerformanceFrequency(&g_boot_freq);
  QueryPerformanceCounter(&g_boot_t0);
}

void boot_log(const wchar_t* stage) {
  if (g_boot_t0.QuadPart == 0) return;
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  const long long freq = g_boot_freq.QuadPart ? g_boot_freq.QuadPart : 1;
  const long long ms = static_cast<long long>((now.QuadPart - g_boot_t0.QuadPart) * 1000 / freq);
  const std::wstring dir = app_data_dir();
  ensure_directory(dir);
  FILE* file = nullptr;
  if (_wfopen_s(&file, (dir + L"\\" + kBootLogFileName).c_str(), L"a, ccs=UTF-8") != 0 ||
      file == nullptr) {
    return;
  }
  fwprintf(file, L"%lldms %s\n", ms, stage);
  fclose(file);
}

}  // namespace xiaotu::shell
