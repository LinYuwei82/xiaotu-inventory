#include "updater_support.h"

#include <shellapi.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <random>
#include <system_error>

#include "shell_paths.h"

namespace fs = std::filesystem;

namespace xiaotu::updater {
namespace {

// 归一化目录：去尾部斜杠、解析相对路径；用于和卸载键里的 InstallLocation 比对。
std::wstring normalizedDirectory(const std::wstring& path) {
  std::error_code ec;
  fs::path normalized = fs::weakly_canonical(path, ec);
  if (ec) normalized = fs::absolute(path, ec);
  std::wstring text = normalized.wstring();
  while (!text.empty() && (text.back() == L'\\' || text.back() == L'/')) text.pop_back();
  return text;
}

}  // namespace

std::wstring downloadDir() {
  std::wstring dir = xiaotu::shell::app_data_dir() + L"\\downloads";
  CreateDirectoryW(dir.c_str(), nullptr);
  return dir;
}

bool isInstalledEdition() {
  const std::wstring dir = xiaotu::shell::exe_directory();
  if (dir.empty()) return false;

  const std::wstring uninstaller = dir + L"\\unins000.exe";
  if (GetFileAttributesW(uninstaller.c_str()) != INVALID_FILE_ATTRIBUTES) return true;

  HKEY key = nullptr;
  const std::wstring sub =
      L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\"
      L"{6E2A9B4D-5C1F-4F3B-9D2E-7A8B1C3D5E6F}_is1";
  if (RegOpenKeyExW(HKEY_CURRENT_USER, sub.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS) {
    return false;
  }
  wchar_t location[MAX_PATH * 4] = {};
  DWORD type = 0;
  DWORD bytes = static_cast<DWORD>(sizeof(location));
  const LONG rc = RegQueryValueExW(key, L"InstallLocation", nullptr, &type,
                                   reinterpret_cast<LPBYTE>(location), &bytes);
  RegCloseKey(key);
  if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || location[0] == L'\0') {
    // 旧安装包没有写 InstallLocation：无法区分时保守按安装版处理。
    return true;
  }
  return _wcsicmp(normalizedDirectory(dir).c_str(),
                  normalizedDirectory(location).c_str()) == 0;
}

std::string readFileUtf8(const std::wstring& path) {
  FILE* f = nullptr;
  _wfopen_s(&f, path.c_str(), L"rb");
  if (!f) return {};
  fseek(f, 0, SEEK_END);
  const long sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (sz <= 0) {
    fclose(f);
    return {};
  }
  std::string text(static_cast<std::size_t>(sz), '\0');
  const size_t got = fread(text.data(), 1, text.size(), f);
  fclose(f);
  text.resize(got);
  return text;
}

std::string readTailUtf8(const std::wstring& path, long max_bytes) {
  FILE* f = nullptr;
  _wfopen_s(&f, path.c_str(), L"rb");
  if (!f) return {};
  fseek(f, 0, SEEK_END);
  const long sz = ftell(f);
  if (sz <= 0) {
    fclose(f);
    return {};
  }
  const long start = sz > max_bytes ? sz - max_bytes : 0;
  fseek(f, start, SEEK_SET);
  std::string text(static_cast<std::size_t>(sz - start), '\0');
  const size_t got = fread(text.data(), 1, text.size(), f);
  fclose(f);
  text.resize(got);
  return text;
}

std::string generateUuid() {
  // 简单随机 UUID（install_id 只用于灰度分桶，不需要真正 GUID）
  static thread_local std::mt19937 gen(std::random_device{}());
  std::uniform_int_distribution<uint32_t> dist;
  char buf[37];
  snprintf(buf, sizeof(buf), "%08x-%04x-%04x-%04x-%08x%04x", dist(gen),
           dist(gen) & 0xffff, (dist(gen) & 0x0fff) | 0x4000,
           (dist(gen) & 0x3fff) | 0x8000, dist(gen), dist(gen) & 0xffff);
  return buf;
}

std::int64_t epochNow() {
  return std::chrono::duration_cast<std::chrono::seconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

bool isShellPackagePath(const std::wstring& path) {
  const std::wstring name = fs::path(path).filename().wstring();
  if (name.size() < 4 || _wcsicmp(name.c_str() + name.size() - 4, L".exe") != 0) {
    return false;
  }
  return name.find(L"xiaotu-shell-") != std::wstring::npos;
}

bool isShellTreePackagePath(const std::wstring& path) {
  const std::wstring name = fs::path(path).filename().wstring();
  if (name.size() < 4 || _wcsicmp(name.c_str() + name.size() - 4, L".zip") != 0) {
    return false;
  }
  return name.find(L"xiaotu-shell-") != std::wstring::npos &&
         name.find(L"-tree.zip") != std::wstring::npos;
}

bool revealInExplorer(const std::wstring& path) {
  const std::wstring params = L"/select,\"" + path + L"\"";
  const auto rc = ShellExecuteW(nullptr, L"open", L"explorer.exe", params.c_str(),
                                nullptr, SW_SHOWNORMAL);
  return reinterpret_cast<INT_PTR>(rc) > 32;
}

std::wstring quoteArg(const std::wstring& arg) {
  std::wstring out = L"\"";
  for (wchar_t c : arg) {
    if (c == L'"') out += L"\"\"";
    else out += c;
  }
  out += L"\"";
  return out;
}

}  // namespace xiaotu::updater
