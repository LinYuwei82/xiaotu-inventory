#include "shell_paths.h"

#include <windows.h>

#include <string>
#include <vector>

#include "host_contract.h"
#include "win_encoding/encoding.h"

namespace xiaotu::shell {

std::wstring exe_directory() {
  std::vector<wchar_t> buf(MAX_PATH);
  for (;;) {
    const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (len == 0) return std::wstring();
    if (len < buf.size() - 1) {
      std::wstring path(buf.data(), len);
      const size_t pos = path.find_last_of(L'\\');
      return pos == std::wstring::npos ? std::wstring() : path.substr(0, pos);
    }
    buf.resize(buf.size() * 2);
  }
}

std::wstring app_data_dir() {
  wchar_t buf[MAX_PATH];
  const DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
  const std::wstring base =
      (len > 0 && len < MAX_PATH) ? std::wstring(buf, len) : exe_directory();
  return base + L"\\" + win_encoding::utf8_to_wide(xiaotu::host::kWinAppDirName);
}

void ensure_directory(const std::wstring& dir) {
  size_t pos = dir.find(L'\\');
  while (pos != std::wstring::npos) {
    CreateDirectoryW(dir.substr(0, pos).c_str(), nullptr);
    pos = dir.find(L'\\', pos + 1);
  }
  CreateDirectoryW(dir.c_str(), nullptr);
}

}  // namespace xiaotu::shell
