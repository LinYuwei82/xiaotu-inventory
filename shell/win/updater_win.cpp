// 小兔进销存 Windows 桌面壳 —— 自动更新桥接层（P1：core/update_engine 薄端口）
//
// 平台端口实现（状态机与判定在 core/update_engine）：
//   状态机与五条内置规则全部在 core/update_engine；本文件只提供：
//   - WinTransport：WinHTTP 拉清单 / 下载（写 .part → 进度回调 → 原子改名）
//   - WinHasher：BCrypt SHA256（小写 hex）
//   - WinInstaller（mote 模式，无协助器）：安装版 ShellExecuteW 静默跑 setup.exe
//     （/RELAUNCH=1 替换与重启交给 Inno），壳 PostMessage WM_CLOSE 优雅退出
//     （shutdown_child 经 Job Object 带走 server 树）；绿色版 explorer /select
//     打开 zip 所在目录返回 MANUAL，用户手动解压覆盖。
//     安装版/绿色版由 HKCU 卸载键判定形态，产物偏好经 check(prefs) 透传。
//   - SystemClock：UTC 秒
//   - WinStore：读写 %LOCALAPPDATA%\com.simem.xiaotu\updater_win.json，
//     检测旧格式键（download_state / pending_local_path / download_progress）
//     时按 §5.3 一次性迁移为引擎 schema 并回写（输入侧兼容，1.1 删除）
//   桥方法按 §5.4 映射旧返回码；statusJson 直接输出引擎 status_json（§2.4，P3）。

#include "updater_win.h"
#include "update_guard.h"

#include <windows.h>

#include <winhttp.h>
#include <bcrypt.h>
#include <shellapi.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <random>
#include <stdexcept>
#include <system_error>
#include <vector>

#include "host_contract.h"
#include "shell_paths.h"
#include "shell_relayup.h"
#include "win_encoding/encoding.h"
#include "xiaotu/update.h"
#include "xiaotu/update_engine.h"
#include "xiaotu/log.h"

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "oleaut32.lib")

namespace fs = std::filesystem;

namespace xiaotu::updater {

// ---- 二进制内构建号标记（供 guard.py 二次校验）
//
// 发布脚本 publish_windows.ps1 从 CMakeCache 读出 XIAOTU_BUILD 写入清单，
// guard.py 上传前扫描绿色包 / setup.exe 里的 EXE 字节，比对清单 build 与
// 本机构建号一致——防止脚本读错 CMakeCache 导致同版本反复提示。
// 这里放一条不会被 LTO 扔掉的静态字符串 "XIAOTU_BUILD=<digits>"。
#ifndef XIAOTU_BUILD_STR
#define STRINGIFY_(x) #x
#define STRINGIFY(x) STRINGIFY_(x)
#define XIAOTU_BUILD_STR STRINGIFY(XIAOTU_BUILD)
#endif
namespace {
constexpr const char kBuildStamp[] = "XIAOTU_BUILD=" XIAOTU_BUILD_STR;
constexpr const char *const kBuildStampRef = kBuildStamp;  // 防优化器丢弃
}

// ---- 辅助工具 ----
// 应用数据目录与建目录统一走 shell_paths（与 main.cpp 同一实现，应用标识来自 host_contract）。

static std::wstring downloadDir() {
  std::wstring dir = xiaotu::shell::app_data_dir() + L"\\downloads";
  CreateDirectoryW(dir.c_str(), nullptr);
  return dir;
}

// 归一化目录：去尾部斜杠、解析相对路径；用于和卸载键里的 InstallLocation 比对。
static std::wstring normalizedDirectory(const std::wstring& path) {
  std::error_code ec;
  std::filesystem::path normalized = std::filesystem::weakly_canonical(path, ec);
  if (ec) normalized = std::filesystem::absolute(path, ec);
  std::wstring text = normalized.wstring();
  while (!text.empty() && (text.back() == L'\\' || text.back() == L'/')) text.pop_back();
  return text;
}

// 安装版/绿色版判定：Inno 安装必写 HKCU\...\Uninstall\{AppId}_is1，
// 绿色版没有卸载键。AppId 与 packaging/win/xiaotu-inventory.iss 同源。
//
// 只看“键存在”会在“装了正式版、又解压一份绿色包运行”时把绿色包误判成安装版：
// 绿色版就会去换安装目录里的单文件，而不是整树更新。所以还要看当前 exe 目录：
//   1) 安装目录里有 Inno 卸载器 unins000.exe → 安装版；
//   2) 卸载键的 InstallLocation 与当前 exe 目录一致 → 安装版；否则按绿色版处理。
static bool isInstalledEdition() {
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

// 读 UTF-8 文件到字符串；失败返回空串（调用方按「无结果」处理）。
static std::string readFileUtf8(const std::wstring& path) {
  FILE* f = nullptr;
  _wfopen_s(&f, path.c_str(), L"rb");
  if (!f) return {};
  fseek(f, 0, SEEK_END);
  long sz = ftell(f);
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

// 读文件末尾 max_bytes 字节（Inno 的 /LOG 尾部，用来在下次启动展示失败原因）。
static std::string readTailUtf8(const std::wstring& path, long max_bytes) {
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

static std::string generateUuid() {
  // 简单随机 UUID（install_id 只用于灰度分桶，不需要真正 GUID）
  static thread_local std::mt19937 gen(std::random_device{}());
  std::uniform_int_distribution<uint32_t> dist;
  char buf[37];
  snprintf(buf, sizeof(buf),
           "%08x-%04x-%04x-%04x-%08x%04x",
           dist(gen), dist(gen) & 0xffff, (dist(gen) & 0x0fff) | 0x4000,
           (dist(gen) & 0x3fff) | 0x8000, dist(gen), dist(gen) & 0xffff);
  return buf;
}

static std::int64_t epochNow() {
  return std::chrono::duration_cast<std::chrono::seconds>(
      std::chrono::system_clock::now().time_since_epoch()).count();
}

// 壳单文件产物的文件名形如 xiaotu-shell-<ver>-win64.exe。
// 清单角色（manifest_artifact_role）优先；旧落盘状态可能没有该字段，按文件名兜底。
static bool isShellPackagePath(const std::wstring& path) {
  const std::wstring name = fs::path(path).filename().wstring();
  if (name.size() < 4 || _wcsicmp(name.c_str() + name.size() - 4, L".exe") != 0) {
    return false;
  }
  return name.find(L"xiaotu-shell-") != std::wstring::npos;
}

// 绿色版整树产物：xiaotu-shell-<ver>-win64-tree.zip（根目录即安装根内容）。
static bool isShellTreePackagePath(const std::wstring& path) {
  const std::wstring name = fs::path(path).filename().wstring();
  if (name.size() < 4 || _wcsicmp(name.c_str() + name.size() - 4, L".zip") != 0) {
    return false;
  }
  return name.find(L"xiaotu-shell-") != std::wstring::npos &&
         name.find(L"-tree.zip") != std::wstring::npos;
}

static bool revealInExplorer(const std::wstring& path) {
  const std::wstring params = L"/select,\"" + path + L"\"";
  const auto rc = ShellExecuteW(nullptr, L"open", L"explorer.exe", params.c_str(),
                                nullptr, SW_SHOWNORMAL);
  return reinterpret_cast<INT_PTR>(rc) > 32;
}

// ---- WinHTTP 拉清单/下载 ----

// 命令行参数加双引号（含空格路径）；内部引号按 Windows 规则翻倍。
static std::wstring quoteArg(const std::wstring& arg) {
  std::wstring out = L"\"";
  for (wchar_t c : arg) {
    if (c == L'"') out += L"\"\"";
    else out += c;
  }
  out += L"\"";
  return out;
}

static bool winhttpGet(const std::string& url, std::string& out_body,
                       std::string& err_code, std::string& err_detail,
                       std::int64_t* total_bytes = nullptr,
                       std::function<bool(const std::string& chunk)> on_chunk = nullptr) {
  // url 拆 host + path
  std::string host = url;
  auto pos = host.find("://");
  if (pos != std::string::npos) host = host.substr(pos + 3);
  std::string path = "/";
  auto slash = host.find('/');
  if (slash != std::string::npos) {
    path = host.substr(slash);
    host = host.substr(0, slash);
  }
  bool is_https = (url.find("https://") == 0);
  // 允许 URL 显式带端口（本地端到端测试用 http://127.0.0.1:18089/...）；
  // WinHttpConnect 的端口参数与主机名分开传，主机名里不能带冒号。
  INTERNET_PORT port = is_https ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT;
  if (host.find(':') != std::string::npos && host.find(']') == std::string::npos) {
    const auto colon = host.rfind(':');
    try {
      const int parsed = std::stoi(host.substr(colon + 1));
      if (parsed > 0 && parsed <= 65535) {
        port = static_cast<INTERNET_PORT>(parsed);
        host = host.substr(0, colon);
      }
    } catch (const std::exception&) {
      // 非数字端口：保留原样，让 WinHTTP 报出明确错误。
    }
  }
  std::wstring host_w(host.begin(), host.end());
  std::wstring path_w(path.begin(), path.end());

  HINTERNET session = WinHttpOpen(L"XiaotuShell/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session) {
    err_code = "HTTP_OPEN_FAILED";
    err_detail = std::to_string(GetLastError());
    return false;
  }
  // 显式超时：WinHTTP 默认 resolve 无限等待，且慢速滴流下载永不报错，
  // 界面会永久卡在「正在准备安装包」。resolve/connect/send 15s，
  // receive 60s（按块计时，每块 60s 无数据才算超时）。
  // 注意：WinHttpSetOption 的 lpBuffer 是 LPVOID，不能传 const DWORD*（MSVC 会报 C2664）。
  DWORD resolve_timeout = 15000, connect_timeout = 15000;
  DWORD send_timeout = 15000, receive_timeout = 60000;
  WinHttpSetOption(session, WINHTTP_OPTION_RESOLVE_TIMEOUT, &resolve_timeout, sizeof(DWORD));
  WinHttpSetOption(session, WINHTTP_OPTION_CONNECT_TIMEOUT, &connect_timeout, sizeof(DWORD));
  WinHttpSetOption(session, WINHTTP_OPTION_SEND_TIMEOUT, &send_timeout, sizeof(DWORD));
  WinHttpSetOption(session, WINHTTP_OPTION_RECEIVE_TIMEOUT, &receive_timeout, sizeof(DWORD));
  HINTERNET connect = WinHttpConnect(session, host_w.c_str(), port, 0);
  if (!connect) {
    WinHttpCloseHandle(session);
    err_code = "HTTP_CONNECT_FAILED";
    err_detail = std::to_string(GetLastError());
    return false;
  }
  HINTERNET request = WinHttpOpenRequest(connect, L"GET", path_w.c_str(), nullptr,
                                         WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         is_https ? WINHTTP_FLAG_SECURE : 0);
  if (!request) {
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    err_code = "HTTP_REQUEST_FAILED";
    err_detail = std::to_string(GetLastError());
    return false;
  }

  bool ok = WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
         && WinHttpReceiveResponse(request, nullptr);

  DWORD status = 0;
  DWORD status_size = sizeof(status);
  WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                      &status, &status_size, WINHTTP_NO_HEADER_INDEX);

  if (!ok || status >= 400) {
    const DWORD last_error = GetLastError();
    char buf[160];
    snprintf(buf, sizeof(buf), "HTTP %lu (winhttp %lu)", status, last_error);
    err_code = "HTTP_ERROR";
    err_detail = buf;
    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    return false;
  }

  // 读 Content-Length（可选）
  DWORD content_len = 0;
  DWORD cl_size = sizeof(content_len);
  WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                      &content_len, &cl_size, WINHTTP_NO_HEADER_INDEX);
  if (total_bytes) *total_bytes = content_len;

  std::vector<char> chunk_buf(64 * 1024);
  bool read_failed = false;
  for (;;) {
    DWORD got = 0;
    if (!WinHttpReadData(request, chunk_buf.data(), static_cast<DWORD>(chunk_buf.size()), &got)) {
      // 读失败不能当成正常结束：否则会写出截断的安装包，
      // 最后以 SHA256 不符收场，掩盖真正的网络错误。
      read_failed = true;
      break;
    }
    if (got == 0) break;
    if (on_chunk) {
      if (!on_chunk(std::string(chunk_buf.data(), got))) {
        // 取消
        WinHttpCloseHandle(request);
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        err_code = "CANCELED";
        err_detail = "";
        return false;
      }
    } else {
      // 只有拉清单（无分块回调）才在内存里攒；下载安装包时逐块写盘，
      // 不能再整包复制进内存（原来 100MB+ 的包会占两份）。
      out_body.append(chunk_buf.data(), got);
    }
  }

  WinHttpCloseHandle(request);
  WinHttpCloseHandle(connect);
  WinHttpCloseHandle(session);
  if (read_failed) {
    err_code = "HTTP_READ_FAILED";
    err_detail = std::to_string(GetLastError());
    return false;
  }
  return true;
}

// ---- BCrypt SHA256 ----

static std::string sha256File(const std::wstring& path) {
  BCRYPT_ALG_HANDLE algo = nullptr;
  BCRYPT_HASH_HANDLE hash = nullptr;
  BYTE* hash_out = nullptr;
  DWORD hash_len = 0;
  std::string result;

  if (BCryptOpenAlgorithmProvider(&algo, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return "";
  DWORD cb = 0;
  // 拿不到摘要长度就不能继续，否则会按 0 字节算出一个空哈希
  if (BCryptGetProperty(algo, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hash_len),
                        sizeof(hash_len), &cb, 0) != 0 || hash_len == 0) {
    BCryptCloseAlgorithmProvider(algo, 0);
    return "";
  }
  if (BCryptCreateHash(algo, &hash, nullptr, 0, nullptr, 0, 0) != 0) {
    BCryptCloseAlgorithmProvider(algo, 0);
    return "";
  }

  FILE* f = nullptr;
  _wfopen_s(&f, path.c_str(), L"rb");
  if (!f) {
    BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algo, 0);
    return "";
  }
  std::vector<char> buf(64 * 1024);
  size_t n = 0;
  while ((n = fread(buf.data(), 1, buf.size(), f)) > 0) {
    BCryptHashData(hash, reinterpret_cast<PUCHAR>(buf.data()), static_cast<ULONG>(n), 0);
  }
  fclose(f);

  hash_out = new BYTE[hash_len];
  BCryptFinishHash(hash, hash_out, hash_len, 0);

  char hex[65];
  for (DWORD i = 0; i < hash_len; ++i) snprintf(hex + i * 2, 3, "%02x", hash_out[i]);
  result = hex;

  delete[] hash_out;
  BCryptDestroyHash(hash);
  BCryptCloseAlgorithmProvider(algo, 0);
  return result;
}

// ---- 平台端口 + 引擎（方案 §5.1） ----

struct UpdaterWin::Impl
    : xiaotu::ITransport,
      xiaotu::IHasher,
      xiaotu::IInstaller,
      xiaotu::IClock,
      xiaotu::IStore {
  std::unique_ptr<xiaotu::UpdateEngine> engine;
  // 壳专属 relayup 源：安装版与绿色版都在 file 模式只替换 xiaotu-shell.exe；
  // 配置不可用（未链接 relayup / 更新器缺失 / 无公钥）时回落 Inno / 绿色包通道。
  xiaotu::shell::ShellRelayupConfig relayup_cfg;
  bool relayup_ok = false;
  // Windows 产物选择偏好：按安装版/绿色版形态与 relayup 可用性算好，
  // 每次 check() 透传给引擎（引擎不持有安装通道语义）。
  xiaotu::ArtifactPrefs artifact_prefs;

  static std::wstring statusPath() {
    return xiaotu::shell::app_data_dir() + L"\\" +
           win_encoding::utf8_to_wide(xiaotu::host::kWinUpdaterStateFile);
  }

  // ITransport::fetch —— 拉清单；错误串沿用旧壳 "CODE:detail" 口径
  bool fetch(const std::string& url, std::string& body, std::string& err) override {
    std::string code, detail;
    if (winhttpGet(url, body, code, detail)) return true;
    err = code + (detail.empty() ? "" : ":" + detail);
    return false;
  }

  // ITransport::download —— 写 dest.part → 进度回调 → 原子改名；
  // 失败/取消留下的半截文件由引擎统一删除（规则 3）。
  bool download(const std::string& url, const fs::path& dest,
                const xiaotu::ProgressFn& on_progress, const xiaotu::CancelFn& cancel,
                std::string& err) override {
    const std::wstring dest_w = dest.native();
    const std::wstring part_w = dest_w + L".part";
    FILE* f = nullptr;
    _wfopen_s(&f, part_w.c_str(), L"wb");
    if (!f) {
      err = "FILE_OPEN";
      return false;
    }
    std::int64_t downloaded = 0;
    std::int64_t total = 0;
    std::string body_unused;  // 逐块写文件，不累积
    std::string code, detail;
    const auto on_chunk = [&](const std::string& chunk) -> bool {
      if (cancel && cancel()) return false;
      fwrite(chunk.data(), 1, chunk.size(), f);
      downloaded += static_cast<std::int64_t>(chunk.size());
      if (on_progress) on_progress(downloaded, total);
      return true;
    };
    bool ok = winhttpGet(url, body_unused, code, detail, &total, on_chunk);
    fclose(f);
    if (!ok) {
      _wremove(part_w.c_str());
      err = code + (detail.empty() ? "" : ":" + detail);
      return false;
    }
    _wremove(dest_w.c_str());
    if (_wrename(part_w.c_str(), dest_w.c_str()) != 0) {
      err = "RENAME_FAILED";
      return false;
    }
    return true;
  }

  // IHasher::sha256_file
  bool sha256_file(const fs::path& p, std::string& hex, std::string& err) override {
    hex = sha256File(p.native());
    if (hex.empty()) {
      err = "SHA256_COMPUTE_FAILED";
      return false;
    }
    return true;
  }

  // IInstaller::install —— mote 模式（无协助器，参考 mote/shell/win/updater_win.cpp）：
  // 安装版：ShellExecuteW 直接静默跑 setup.exe，文件替换与重启全部外包给
  //   Inno Setup（/CLOSEAPPLICATIONS 释放文件锁、/RELAUNCH=1 装完自动拉起新壳）。
  //   返回 STARTED 后壳 PostMessage WM_CLOSE 优雅退出（Job Object 带走 server 树）。
  // 绿色版：explorer /select 打开更新包所在目录，返回 MANUAL——用户关闭本程序后
  //   手动解压覆盖，重开即完成更新。引擎 load() 会把 INSTALLING 回退 DONE、
  //   pending 保留，覆盖前重开仍会继续提示待安装。
  xiaotu::InstallResult install(const xiaotu::PendingPackage& pkg) override {
    const std::wstring path = pkg.path.native();
    if (path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
      return {false, "FAILED", "PENDING_MISSING"};
    }
    // 壳单文件 / 绿色版整树：走 relayup，分别用 file / archive 模式。
    // 引擎已按清单完成下载 + SHA256 校验；relayup 会用自己签名的 feed 再校验一次，
    // 然后拉起更新器等本进程退出后替换并重启。这里返回 STARTED，main.cpp 收到后
    // PostMessage WM_CLOSE，WM_DESTROY → shutdown_child 先停 server 再退出。
    const auto st = engine->status();
    const std::string role = st.value("manifest_artifact_role", "");
    const bool tree_role = role == "shell-tree" || isShellTreePackagePath(path);
    const bool file_role = role == "shell" ||
                           (!tree_role && isShellPackagePath(path));
    if (tree_role || file_role) {
      if (!relayup_ok) {
        return {false, "FAILED", "RELAYUP_UNAVAILABLE"};
      }
      log_info(tree_role ? "更新：绿色版整树更新，交给 relayup（archive 模式）"
                         : "更新：壳单文件更新，交给 relayup（file 模式）");
      const auto outcome = xiaotu::shell::shell_relayup_run_update(
          relayup_cfg, current_product_version(),
          static_cast<int>(current_build_number()), tree_role);
      if (outcome.ok) {
        // 交接前落标记：更新器若没能拉起新壳，下次启动或看门狗据此提示手动安装。
        xiaotu::shell::write_update_handoff(
            current_product_version(), static_cast<int>(current_build_number()),
            pkg.version, static_cast<int>(pkg.build));
        return {true, xiaotu::host::kCodeStarted, ""};
      }
      log_warn("更新：relayup 交接失败 " + outcome.code + " " + outcome.message);
      // 预检失败（目录不可写 / 有用户文件）回退到“打开更新包目录手动覆盖”。
      if (tree_role &&
          (outcome.code == "READONLY" || outcome.code == "USER_FILES")) {
        (void)revealInExplorer(path);
      }
      return {false, "FAILED",
              "RELAYUP_" + outcome.code + (outcome.message.empty() ? "" : ":" + outcome.message)};
    }
    const bool is_zip = path.size() >= 4 &&
                        _wcsicmp(path.c_str() + path.size() - 4, L".zip") == 0;
    if (is_zip) {
      // 绿色版手动通道：只打开目录并选中 zip，不做自动替换（避免重新引入协助器）。
      if (!revealInExplorer(path)) {
        return {false, "FAILED", "OPEN_FAILED"};
      }
      return {true, xiaotu::host::kCodeManual, ""};
    }
    // 安装版：静默安装，替换+重启交给 Inno。
    // 用 CreateProcessW 而非 ShellExecuteW：同步可判定（失败带真实
    // GetLastError 诊断码），且加 CREATE_BREAKAWAY_FROM_JOB 防御壳被
    // 外部 job 包裹时 setup 遭连坐（main.cpp job 侧已开 BREAKAWAY_OK）。
    // 本 setup 为 PrivilegesRequired=lowest，无需 UAC 提升，可直接启动。
    const std::wstring logs_dir = xiaotu::shell::app_data_dir() + L"\\logs";
    CreateDirectoryW(logs_dir.c_str(), nullptr);
    const std::wstring log_path = logs_dir + L"\\update-setup.log";
    // 旧日志先删：下面用「日志文件是否出现」判断 Inno 是否真的跑起来了，
    // 残留的旧文件会造成误判。
    _wremove(log_path.c_str());

    // 拉起前落盘本次安装标记：setup 会把本进程 taskkill 掉，只有这份文件
    // 能让下一次启动判断「装成没装成」，失败时还能带上 Inno 日志尾部。
    {
      nlohmann::json marker = {
          {"target_version", pkg.version},
          {"target_build", pkg.build},
          {"started_epoch", epochNow()},
      };
      FILE* mf = nullptr;
      if (_wfopen_s(&mf, (xiaotu::shell::app_data_dir() + L"\\update-launch.json").c_str(), L"wb") == 0 && mf) {
        const std::string text = marker.dump();
        fwrite(text.data(), 1, text.size(), mf);
        fclose(mf);
      }
    }

    STARTUPINFOW setup_si{};
    setup_si.cb = sizeof(setup_si);
    setup_si.dwFlags = STARTF_USESHOWWINDOW;
    setup_si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION setup_pi{};
    // /LOG 是排错的关键：以前 /SUPPRESSMSGBOXES 会把安装器的错误框一起吞掉，
    // 失败后既没有日志也没有提示，只能看到「窗口消失」。
    std::wstring setup_cmd = quoteArg(path) +
        L" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS /RELAUNCH=1 /LOG=" +
        quoteArg(log_path);
    std::vector<wchar_t> setup_buf(setup_cmd.begin(), setup_cmd.end());
    setup_buf.push_back(L'\0');
    if (!CreateProcessW(path.c_str(), setup_buf.data(), nullptr, nullptr, FALSE,
                        CREATE_BREAKAWAY_FROM_JOB, nullptr, nullptr, &setup_si, &setup_pi)) {
      return {false, "FAILED",
              "SETUP_LAUNCH_FAILED=" + std::to_string(GetLastError())};
    }
    // 确认 Inno 真的启动（日志出现）再返回 STARTED；进程一创建就退出的坏包/
    // 被杀软拦截不应该表现成「点安装就闪退」。最多等 8 秒。
    bool log_seen = false;
    bool exited = false;
    DWORD exit_code = 0;
    for (int waited = 0; waited < 8000; waited += 200) {
      if (GetFileAttributesW(log_path.c_str()) != INVALID_FILE_ATTRIBUTES) {
        log_seen = true;
        break;
      }
      if (WaitForSingleObject(setup_pi.hProcess, 200) == WAIT_OBJECT_0) {
        exited = true;
        GetExitCodeProcess(setup_pi.hProcess, &exit_code);
        break;
      }
    }
    CloseHandle(setup_pi.hThread);
    CloseHandle(setup_pi.hProcess);
    if (!log_seen && exited) {
      return {false, "FAILED", "SETUP_EXITED_EARLY=" + std::to_string(exit_code)};
    }
    return {true, xiaotu::host::kCodeStarted, ""};
  }

  // IClock::now_epoch
  std::int64_t now_epoch() const override { return epochNow(); }

  // IStore::load —— 读 updater_win.json；旧格式键按 §5.3 一次性迁移为引擎 schema。
  // 迁移结果回写由引擎 load() 末尾的 persist 完成（新文件不再有旧键）。
  bool load(std::string& out_json, std::string& err) override {
    FILE* f = nullptr;
    _wfopen_s(&f, statusPath().c_str(), L"rb, ccs=UTF-8");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return false; }
    std::string text(static_cast<std::size_t>(sz), '\0');
    const size_t got = fread(text.data(), 1, text.size(), f);
    fclose(f);
    text.resize(got);
    nlohmann::json j;
    try {
      j = nlohmann::json::parse(text);
    } catch (...) {
      err = "STATUS_FILE_CORRUPT";
      return false;  // 损坏文件按空状态起步，下次 persist 覆盖
    }
    if (!j.is_object()) return false;
    // 旧格式判定：有 download_state、没有引擎的 state 键。
    if (!j.contains("state") && j.contains("download_state")) {
      std::string ds;
      if (j.contains("download_state") && j["download_state"].is_string())
        ds = j["download_state"].get<std::string>();
      const char* state = "IDLE";
      if (ds == "RUNNING") state = "DOWNLOADING";
      else if (ds == "DONE") state = "DONE";
      else if (ds == "FAILED") state = "FAILED";
      j["state"] = state;
      if (j.contains("pending_local_path") && j["pending_local_path"].is_string())
        j["pending_path"] = j["pending_local_path"];
      // download_progress "a/b (x%)" → bytes_done / bytes_total；
      // DONE 态旧壳不落盘进度，按 pending_size 补齐（避免重启后显示 0 B）。
      long long done = 0, total = 0;
      if (j.contains("download_progress") && j["download_progress"].is_string()) {
#pragma warning(push)
#pragma warning(disable : 4996)  // 输入为自己读回的 JSON 字符串，sscanf 无越界风险
        sscanf(j["download_progress"].get<std::string>().c_str(), "%lld/%lld", &done, &total);
#pragma warning(pop)
      }
      std::int64_t pending_size = 0;
      if (j.contains("pending_size") && j["pending_size"].is_number_integer())
        pending_size = j["pending_size"].get<std::int64_t>();
      if (std::string(state) == "DONE" && pending_size > 0) { done = pending_size; total = pending_size; }
      if (done > 0) j["bytes_done"] = done;
      if (total > 0) j["bytes_total"] = total;
      j.erase("download_state");
      j.erase("pending_local_path");
      j.erase("download_progress");
    }
    out_json = j.dump();
    return true;
  }

  // IStore::save
  bool save(const std::string& json, std::string& err) override {
    FILE* f = nullptr;
    _wfopen_s(&f, statusPath().c_str(), L"wb, ccs=UTF-8");
    if (!f) {
      err = "STATUS_FILE_WRITE_FAILED";
      return false;
    }
    fwrite(json.data(), 1, json.size(), f);
    fclose(f);
    return true;
  }
};

// ---- UpdaterWin 单例 ----

UpdaterWin::UpdaterWin() : impl_(std::make_unique<Impl>()) {
  // 状态文件写在应用数据目录下；首次运行时该目录可能还不存在（load 会静默失败，反而
  // 让首查结果落不了盘）。
  xiaotu::shell::ensure_directory(xiaotu::shell::app_data_dir());
  xiaotu::EngineConfig cfg;
  cfg.platform = "windows";
  cfg.channel = "stable";
  // install_id 只用于灰度分桶：先给一个随机值，load() 读到落盘 id 会覆盖，
  // 首次运行生成的这个随引擎首次 persist 固定下来。
  cfg.install_id = generateUuid();
  // 旧壳行为对齐（§5.2）：checkNow 无手动冷却（引擎已移除该机制）；
  // 自动间隔 24h 兜底，实际节奏由本壳 autoCheckLoop 的 24h±2h 抖动 / 失败退避控制；
  // 旧 v2 路径不查 min_os，保持行为不变。
  cfg.auto_check_interval_seconds = 86400;
  cfg.ignore_min_os = true;
  cfg.download_dir = fs::path(downloadDir());
  cfg.public_key_base64 = XIAOTU_UPDATE_PUBKEY;
  // 安装版壳优先 setup，绿色版壳优先 portable.zip（清单缺省回落 setup）。
  impl_->artifact_prefs.portable = !isInstalledEdition();
  // 壳专属 relayup 源可用时优先清单里的 shell 产物（单文件替换）；
  // 没有 shell 产物或 relayup 不可用时按上面的 setup/portable 规则回落。
  {
    std::string relayup_error;
    impl_->relayup_ok = xiaotu::shell::shell_relayup_configure(
        fs::path(xiaotu::shell::exe_directory()),
        fs::path(xiaotu::shell::app_data_dir()), impl_->relayup_cfg, relayup_error);
    if (!impl_->relayup_ok) {
      log_info("更新：relayup 壳通道不可用，回落 Inno / 绿色包：" + relayup_error);
    }
    impl_->artifact_prefs.shell = impl_->relayup_ok;
    // 绿色版：relayup 可用时优先 shell-tree 整树归档；安装版保持单文件 shell。
    impl_->artifact_prefs.shell_tree = impl_->relayup_ok && !isInstalledEdition();
  }
  if (cfg.public_key_base64.empty())
    log_warn("更新：未配置 XIAOTU_UPDATE_PUBKEY，跳过 Ed25519 验签");

  xiaotu::UpdateEngine::Deps deps;
  deps.transport = impl_.get();
  deps.hasher = impl_.get();
  deps.installer = impl_.get();
  deps.clock = impl_.get();
  deps.store = impl_.get();
  impl_->engine = std::make_unique<xiaotu::UpdateEngine>(deps, std::move(cfg));
  // load() 内含：旧格式迁移、崩溃恢复（下载/安装中断回退）、
  // 已装覆盖的残留 pending 清理（1.0.4「装完仍提示待安装」回归点）。
  impl_->engine->load();
}

UpdaterWin::~UpdaterWin() {
  auto_check_stop_ = true;
  if (auto_check_thread_.joinable()) auto_check_thread_.join();
  if (check_thread_.joinable()) check_thread_.join();
  if (download_thread_.joinable()) download_thread_.join();
  if (install_thread_.joinable()) install_thread_.join();
}

UpdaterWin& UpdaterWin::instance() {
  static UpdaterWin inst;
  return inst;
}

void UpdaterWin::start(const std::string& manifest_url, const std::string& channel) {
  {
    std::lock_guard<std::mutex> lock(url_mutex_);
    manifest_url_ = manifest_url;
  }
  if (manifest_url.empty()) return;
  impl_->engine->configure(manifest_url, channel);
  // 只启动一个自动检查线程：线程保存在成员里，析构时 join。重复调用 start 不会再起线程。
  if (auto_check_thread_.joinable()) return;
  auto_check_stop_ = false;
  auto_check_thread_ = std::thread([this] { autoCheckLoop(); });
}

void UpdaterWin::autoCheckLoop() {
  // 启动 30s 后首次检查
  for (int i = 0; i < 30 && !auto_check_stop_; ++i)
    std::this_thread::sleep_for(std::chrono::seconds(1));
  while (!auto_check_stop_) {
    std::string url;
    {
      std::lock_guard<std::mutex> lock(url_mutex_);
      url = manifest_url_;
    }
    if (url.empty()) break;

    // 只在 auto_check=true 时自动检查（开关位由引擎落盘，跨重启保持）
    {
      const auto st = impl_->engine->status();
      if (!st.value("auto_check", true) || !st.value("enabled", true)) {
        // 等 1 分钟再看
        for (int i = 0; i < 60 && !auto_check_stop_; ++i)
          std::this_thread::sleep_for(std::chrono::seconds(1));
        continue;
      }
    }

    // 与手动检查共用 check_running_ 门闩：用户正在手动检查时跳过本轮，
    // 避免两个线程同时改引擎状态。doCheck 在本线程同步跑，下面的失败计数才可靠。
    if (!check_running_.exchange(true)) {
      doCheck(nullptr);  // 后台，回调为空
      check_running_ = false;
    }

    // 与 macOS 壳 / core 同一口径：失败按 1 分钟 → 10 分钟 → 1 小时退避，
    // 成功一次即回到 24h±2h。否则清单 404 时仍按天重试，界面会长时间停在旧状态。
    const int failures = impl_->engine->status().value("consecutive_failures", 0);
    int wait;
    if (failures > 0) {
      wait = static_cast<int>(xiaotu::check_retry_delay(failures));
    } else {
      int jitter = (rand() % 4 - 2) * 3600;
      wait = 86400 + jitter;
    }
    for (int i = 0; i < wait && !auto_check_stop_; ++i)
      std::this_thread::sleep_for(std::chrono::seconds(1));
  }
}

void UpdaterWin::checkNow(Completion cb) {
  // 网络检查最长可达 15s 连接 + 60s 接收，绝不能在 UI 线程同步跑，
  // 否则点一下「检查更新」整个窗口就假死。这里只负责起后台线程。
  if (check_running_.exchange(true)) {
    if (cb) cb("NO_UPDATE", "");  // 已有检查在跑，本轮按无更新返回
    return;
  }
  try {
    std::lock_guard<std::mutex> lock(thread_mutex_);
    if (check_thread_.joinable()) check_thread_.join();
    check_thread_ = std::thread([this, cb] {
      doCheck(cb);
      check_running_ = false;
    });
  } catch (const std::system_error&) {
    check_running_ = false;
    if (cb) cb("NO_UPDATE", "THREAD_START_FAILED");
  }
}

void UpdaterWin::doCheck(const Completion& cb) {
  std::string url;
  {
    std::lock_guard<std::mutex> lock(url_mutex_);
    url = manifest_url_;
  }
  if (url.empty()) {
    if (cb) cb("UPDATE_UNAVAILABLE", "未配置清单地址");
    return;
  }

  const bool judged = impl_->engine->check(/*manual=*/true, impl_->artifact_prefs);
  const auto st = impl_->engine->status();
  const std::string state = st.value("state", "");
  const std::string last_result = st.value("last_result", "");
  const std::string last_error = st.value("last_error", "");

  if (judged) {
    // 判定码映射（§5.4）：可用更新回版本号；其余「无更新」类（含已跳过、
    // 灰度未命中、通道不符）统一 NO_UPDATE，与旧壳前端文案一致。
    if (last_result == xiaotu::host::kCodeUpdateAvailable) {
      // 与 macOS 壳对齐：prefetch 开启时检出更新即后台预取（无头会话/无人
      // 点面板也能走通 下载→验签→pending 链路），安装仍须用户显式确认。
      // downloadUpdate 自带并发与状态防护，重复触发返回 ALREADY_RUNNING。
      if (st.value("prefetch", true)) downloadUpdate(nullptr);
      if (cb) cb(xiaotu::host::kCodeUpdateAvailable, st.value("version", ""));
    } else {
      if (cb) cb("NO_UPDATE", "");
    }
    return;
  }

  // 未得到判定：下载/安装进行中（引擎拒绝重入）按无更新回，不改写检查记录。
  if (state == "DOWNLOADING" || state == "INSTALLING") {
    if (cb) cb("NO_UPDATE", "");
    return;
  }

  // 检查失败：把引擎错误串映射回旧壳返回码（§5.4）。
  std::string code;
  if (last_error == "MANIFEST_JSON_INVALID") {
    code = "MANIFEST_PARSE_ERROR";
  } else if (last_error == "MANIFEST_SIGNATURE_INVALID") {
    code = "SIGNATURE_INVALID";
  } else if (last_error.rfind("MANIFEST_", 0) == 0) {
    code = "MANIFEST_INVALID";  // parse_manifest 的稳定错误码
  } else {
    code = "FETCH_FAILED";  // HTTP_* 等传输错误
  }
  if (cb) cb(code, last_error);
}

void UpdaterWin::downloadUpdate(Completion cb) {
  std::lock_guard<std::mutex> lock(thread_mutex_);
  if (download_running_) {
    // 已有下载在跑：前端应继续轮询状态，不要重复发起。
    if (cb) cb("ALREADY_RUNNING", "");
    return;
  }
  const auto st = impl_->engine->status();
  const std::string state = st.value("state", "IDLE");
  // 旧壳口径：清单没给出待更新包（sha/url 缺失、无待更新版本）→ NO_PENDING_UPDATE。
  if (state != "UPDATE_AVAILABLE" && state != "FAILED" && state != "DONE") {
    log_warn("更新：下载被拒，没有待更新版本");
    if (cb) cb(xiaotu::host::kCodeNoPendingUpdate, "");
    return;
  }
  if (st.value("manifest_setup_url", "").empty() || st.value("manifest_sha256", "").empty()) {
    if (cb) cb(xiaotu::host::kCodeNoPendingUpdate, "");
    return;
  }

  // 上一轮线程已结束但还没回收：先 join，再复用成员（不能 detach，否则析构时可能访问已销毁的 this）。
  if (download_thread_.joinable()) download_thread_.join();
  download_running_ = true;
  try {
    download_thread_ = std::thread([this, cb] {
      const bool ok = impl_->engine->download_pending();
      download_running_ = false;
      const auto st2 = impl_->engine->status();
      const std::string last_result = st2.value("last_result", "");
      if (ok) {
        log_info("更新：下载完成并通过 SHA256 校验");
        if (cb) cb("DOWNLOADED", "");
      } else if (last_result == "CANCELED") {
        if (cb) cb("CANCELED", "");
      } else {
        log_warn("更新：下载失败 " + st2.value("last_error", ""));
        if (cb) cb("FAILED", st2.value("last_error", ""));
      }
    });
  } catch (const std::system_error&) {
    download_running_ = false;
    if (cb) cb("FAILED", "THREAD_START_FAILED");
  }
}

void UpdaterWin::cancelPrefetch(Completion cb) {
  if (!download_running_) {
    if (cb) cb("NOT_RUNNING", "");
    return;
  }
  // 引擎置取消标志，transport 的分块回调读到后中断；半截文件由引擎删除。
  impl_->engine->cancel_download();
  if (cb) cb("CANCELED", "");
}

void UpdaterWin::installUpdate(Completion cb) {
  // 与 macOS（Sparkle）单入口对齐：包还没下载时先补下载再安装。
  // 整包 SHA256 与拉起 setup 都可能耗时，全部放后台线程，UI 只等封送回来的结果。
  std::lock_guard<std::mutex> lock(thread_mutex_);
  if (install_running_) {
    if (cb) cb("ALREADY_RUNNING", "");
    return;
  }
  if (install_thread_.joinable()) install_thread_.join();
  install_running_ = true;
  try {
    install_thread_ = std::thread([this, cb] {
      installWorker(cb);
      install_running_ = false;
    });
  } catch (const std::system_error&) {
    install_running_ = false;
    if (cb) cb("OPEN_FAILED", "THREAD_START_FAILED");
  }
}

void UpdaterWin::installWorker(const Completion& cb) {
  // 后台预取正在跑：等它结束，成功就直接用它的产物，不再重复下载。
  while (download_running_) std::this_thread::sleep_for(std::chrono::milliseconds(300));

  const auto st = impl_->engine->status();
  const std::string state = st.value("state", "IDLE");
  const bool not_ready =
      (state == "UPDATE_AVAILABLE" || state == "FAILED") &&
      st.value("pending_path", "").empty();
  if (!not_ready) {
    start_install(cb);
    return;
  }
  const bool have_pkg = !impl_->engine->status().value("pending_path", "").empty();
  if (have_pkg || impl_->engine->download_pending()) {
    start_install(cb);
    return;
  }
  const auto s = impl_->engine->status();
  const std::string lr = s.value("last_result", "");
  log_warn("更新：安装前补下载失败 " + s.value("last_error", ""));
  if (cb) cb(lr == "CANCELED" ? "CANCELED" : "FAILED", s.value("last_error", ""));
}

void UpdaterWin::start_install(Completion cb) {
  // 引擎在进入 INSTALLING 前强制重校验大小 + SHA256（规则 2）：
  // 下载完成后文件可能被杀软隔离、截断或清理，安装器带 /CLOSEAPPLICATIONS，
  // 一旦拉起就会先关掉本程序——坏包照跑就表现为「点安装直接闪退、回不来」。
  const auto res = impl_->engine->try_install();
  if (res.started) {
    // MANUAL=绿色版已打开目录待用户手动覆盖；STARTED=setup 已启动静默安装。
    log_info("更新：安装流程已启动 code=" + res.code);
    if (cb) cb(res.code, "");
    return;
  }
  if (res.code == xiaotu::host::kCodeNoPendingUpdate) {
    if (cb) cb(xiaotu::host::kCodeNoPendingUpdate, "");
  } else if (res.code == "VERIFY_FAILED") {
    log_warn("更新：安装前校验失败，已丢弃坏包 " + res.error);
    if (cb) cb(xiaotu::host::kCodeNoPendingUpdate, "PACKAGE_INVALID");
  } else if (res.code == xiaotu::host::kCodeUnavailable) {
    if (cb) cb("UPDATE_UNAVAILABLE", res.error);
  } else {
    log_warn("更新：启动安装程序失败 " + res.error);
    if (cb) cb("OPEN_FAILED", res.error);
  }
}

void UpdaterWin::setOptions(bool auto_check, bool prefetch, Completion cb) {
  // enabled 恒为 true：旧壳没有关总开关的入口，start() 即启用。
  impl_->engine->set_options(true, auto_check, prefetch);
  if (cb) cb(xiaotu::host::kCodeUpdated, "");
}

std::string UpdaterWin::statusJson() const {
  // P3 起直接输出引擎统一 status_json（方案 §2.4）：
  // 旧壳键 download_state/download_progress/pending_local_path 的适配已删除，
  // 前端 normalizeUpdateStatus 按引擎字段归一。
  return impl_->engine->status_json();
}

void UpdaterWin::checkMinSupportedVersion(Completion cb) {
  // 简单实现：当前 shell 不直接查 health endpoint；让前端调壳内服务端的 /api/health
  // 或在 shell 里加一个直连。暂留 TODO。
  if (cb) cb(xiaotu::host::kCodeUnavailable, "checkMinSupportedVersion 未实现");
}

std::string UpdaterWin::installResultJson() const {
  // 读取协助器（1.0.19–1.0.23，已随协助器链路删除）留下的
  // apply-state.json + install-result.json，仅用于旧壳升级上来后的
  // 「更新成功」一次性提示；新壳安装不再产生这两份文件。1.1 删除本读取。
  // interrupted：apply-state 停在 installing 超过 600s（协助器/安装器中途没命）。
  const std::wstring updates = xiaotu::shell::app_data_dir() + L"\\updates";
  nlohmann::json out = {{"apply", nullptr}, {"result", nullptr}, {"interrupted", false}};
  const std::string apply_text = readFileUtf8(updates + L"\\apply-state.json");
  if (!apply_text.empty()) {
    auto j = nlohmann::json::parse(apply_text, nullptr, false);
    if (!j.is_discarded() && j.is_object()) {
      std::int64_t age = 0;
      HANDLE h = CreateFileW((updates + L"\\apply-state.json").c_str(), GENERIC_READ,
                             FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
      if (h != INVALID_HANDLE_VALUE) {
        FILETIME write_time;
        if (GetFileTime(h, nullptr, nullptr, &write_time)) {
          FILETIME now_ft;
          GetSystemTimeAsFileTime(&now_ft);
          ULARGE_INTEGER now_u, then_u;
          now_u.LowPart = now_ft.dwLowDateTime;
          now_u.HighPart = now_ft.dwHighDateTime;
          then_u.LowPart = write_time.dwLowDateTime;
          then_u.HighPart = write_time.dwHighDateTime;
          age = static_cast<std::int64_t>((now_u.QuadPart - then_u.QuadPart) / 10000000);
        }
        CloseHandle(h);
      }
      j["age_seconds"] = age;
      out["apply"] = j;
      if (j.value("state", "") == "installing" && age > 600) out["interrupted"] = true;
    }
  }
  const std::string result_text = readFileUtf8(updates + L"\\install-result.json");
  if (!result_text.empty()) {
    auto j = nlohmann::json::parse(result_text, nullptr, false);
    if (!j.is_discarded() && j.is_object()) out["result"] = j;
  }
  // 新壳（mote 模式）拉起 setup 前落的标记：进程被安装器直接结束，
  // 只有这里能在下次启动判断「装成没装成」，并把 Inno 日志尾部带回给前端。
  const std::string launch_text = readFileUtf8(xiaotu::shell::app_data_dir() + L"\\update-launch.json");
  if (!launch_text.empty()) {
    auto j = nlohmann::json::parse(launch_text, nullptr, false);
    if (!j.is_discarded() && j.is_object()) {
      const std::string log_tail = readTailUtf8(xiaotu::shell::app_data_dir() + L"\\logs\\update-setup.log", 4000);
      if (!log_tail.empty()) j["setup_log_tail"] = log_tail;
      out["launch"] = j;
    }
  }
  out["current_version"] = current_product_version();
  out["current_build"] = current_build_number();
  // Inno 日志可能含非 UTF-8 字节；用 replace 策略避免 dump() 抛异常。
  return out.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

void UpdaterWin::ackInstallResult() {
  // 一次性展示：删掉结果文件与本次安装标记即完成 ack。
  const std::wstring updates = xiaotu::shell::app_data_dir() + L"\\updates";
  DeleteFileW((updates + L"\\install-result.json").c_str());
  DeleteFileW((updates + L"\\apply-state.json").c_str());
  DeleteFileW((xiaotu::shell::app_data_dir() + L"\\update-launch.json").c_str());
}

}  // namespace xiaotu::updater
