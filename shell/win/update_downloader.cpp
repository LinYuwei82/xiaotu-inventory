#include "update_downloader.h"

#include <windows.h>

#include <winhttp.h>
#include <bcrypt.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <system_error>
#include <vector>

#include "host_contract.h"
#include "shell_paths.h"
#include "win_encoding/encoding.h"
#include "xiaotu/log.h"

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")

namespace fs = std::filesystem;

namespace xiaotu::updater {
namespace {

// ---- WinHTTP 拉清单/下载（自 updater_win.cpp 搬迁，清单与安装包共用） ----

void close_handles(HINTERNET request, HINTERNET connect, HINTERNET session) {
  if (request) WinHttpCloseHandle(request);
  if (connect) WinHttpCloseHandle(connect);
  if (session) WinHttpCloseHandle(session);
}

}  // namespace

bool winhttp_get(const std::string& url, std::string& out_body, std::string& err_code,
                 std::string& err_detail, std::int64_t* total_bytes,
                 const std::function<bool(const std::string& chunk)>& on_chunk) {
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
    close_handles(request, connect, session);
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
        close_handles(request, connect, session);
        err_code = "CANCELED";
        err_detail = "";
        return false;
      }
    } else {
      // 只有拉清单（无分块回调）才在内存里攒；下载安装包时逐块写盘，
      // 不能再整包复制进内存（100MB+ 的包会占两份）。
      out_body.append(chunk_buf.data(), got);
    }
  }

  close_handles(request, connect, session);
  if (read_failed) {
    err_code = "HTTP_READ_FAILED";
    err_detail = std::to_string(GetLastError());
    return false;
  }
  return true;
}

// ---- BCrypt SHA256（自 updater_win.cpp 搬迁） ----

std::string sha256_file(const std::wstring& path) {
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

// ---- ShellDownloader ----

namespace {

void remove_quiet(const fs::path& p) {
  std::error_code ec;
  fs::remove(p, ec);
}

fs::path part_path_of(const fs::path& p) {
  fs::path out = p;
  out += ".part";
  return out;
}

// 文件 mtime → Unix 秒；读不到按 0（最旧）处理，只影响历史包保留排序。
std::int64_t file_mtime_epoch(const fs::path& p) {
  std::error_code ec;
  const auto ftime = fs::last_write_time(p, ec);
  if (ec) return 0;
  const auto sys = std::chrono::system_clock::now() + (ftime - fs::file_time_type::clock::now());
  return std::chrono::duration_cast<std::chrono::seconds>(sys.time_since_epoch()).count();
}

}  // namespace

fs::path ShellDownloader::state_path() const {
  return fs::path(xiaotu::shell::app_data_dir()) /
         fs::path(win_encoding::utf8_to_wide(xiaotu::host::kWinUpdaterDownloadFile));
}

void ShellDownloader::persist_locked() {
  nlohmann::json j = {
      {"state", xiaotu::shell::download_phase_name(phase_.load())},
      {"bytes_done", bytes_done_},
      {"bytes_total", bytes_total_},
      {"pending_path", pending_path_},
      {"pending_size", pending_size_},
      {"downloaded_sha256", downloaded_sha256_},
      {"last_result", last_result_},
      {"last_error", last_error_},
      {"prefetch", prefetch_},
  };
  FILE* f = nullptr;
  _wfopen_s(&f, state_path().c_str(), L"wb, ccs=UTF-8");
  if (!f) return;  // 落盘失败不影响内存状态
  const std::string text = j.dump(2);
  fwrite(text.data(), 1, text.size(), f);
  fclose(f);
}

void ShellDownloader::load_persisted() {
  state_corrupt_ = false;
  FILE* f = nullptr;
  _wfopen_s(&f, state_path().c_str(), L"rb, ccs=UTF-8");
  if (!f) return;
  fseek(f, 0, SEEK_END);
  const long sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (sz <= 0) {
    fclose(f);
    // 正常落盘不会写出空文件；空文件与解析失败同按损坏处理（跳过目录清理）。
    state_corrupt_ = true;
    return;
  }
  std::string text(static_cast<std::size_t>(sz), '\0');
  const size_t got = fread(text.data(), 1, text.size(), f);
  fclose(f);
  text.resize(got);
  nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object()) {
    state_corrupt_ = true;  // 损坏文件按空状态起步，并禁止本轮目录清理
    return;
  }

  std::lock_guard<std::mutex> lock(mutex_);
  std::string state_name;
  if (j.contains("state") && j["state"].is_string()) state_name = j["state"].get<std::string>();
  DownloadPhase parsed = DownloadPhase::kIdle;
  if (xiaotu::shell::download_phase_from_name(state_name, parsed)) phase_ = parsed;
  if (j.contains("bytes_done") && j["bytes_done"].is_number_integer())
    bytes_done_ = j["bytes_done"].get<std::int64_t>();
  if (j.contains("bytes_total") && j["bytes_total"].is_number_integer())
    bytes_total_ = j["bytes_total"].get<std::int64_t>();
  if (j.contains("pending_path") && j["pending_path"].is_string())
    pending_path_ = j["pending_path"].get<std::string>();
  if (j.contains("pending_size") && j["pending_size"].is_number_integer())
    pending_size_ = j["pending_size"].get<std::int64_t>();
  if (j.contains("downloaded_sha256") && j["downloaded_sha256"].is_string())
    downloaded_sha256_ = j["downloaded_sha256"].get<std::string>();
  if (j.contains("last_result") && j["last_result"].is_string())
    last_result_ = j["last_result"].get<std::string>();
  if (j.contains("last_error") && j["last_error"].is_string())
    last_error_ = j["last_error"].get<std::string>();
  const bool had_prefetch = j.contains("prefetch") && j["prefetch"].is_boolean();
  if (had_prefetch) prefetch_ = j["prefetch"].get<bool>();

  // 收敛：下载中被杀 → 回 IDLE 可重下（bytes 清零）；取消同样回 IDLE。
  const auto phase = phase_.load();
  if (phase == DownloadPhase::kRunning || phase == DownloadPhase::kCanceled) {
    phase_ = DownloadPhase::kIdle;
    bytes_done_ = 0;
    pending_path_.clear();
    pending_size_ = 0;
    persist_locked();
    return;
  }
  // DONE 但文件已丢 / 大小或 SHA256 与落盘记录不符（被杀软隔离、截断、
  // 同名替换）→ 删掉坏包并回 IDLE。若不校验，phase_ 停在 DONE，download()
  // 要求 IDLE 会直接拒绝，安装只能卡在 FAILED，坏文件与 .part 也无人清理。
  if (phase == DownloadPhase::kDone) {
    const fs::path pending =
        pending_path_.empty() ? fs::path() : fs::path(win_encoding::utf8_to_wide(pending_path_));
    std::error_code ec;
    const bool exists = !pending.empty() && fs::exists(pending, ec);
    std::int64_t actual_size = 0;
    std::string actual_sha;
    if (exists) {
      const auto sz = fs::file_size(pending, ec);
      if (!ec) actual_size = static_cast<std::int64_t>(sz);
      // 没有记录 sha 时只用大小核对，省掉一次整包哈希。
      if (!downloaded_sha256_.empty()) actual_sha = sha256_file(pending.wstring());
    }
    if (!xiaotu::shell::download_done_state_valid(exists, actual_size, actual_sha,
                                                  pending_size_, downloaded_sha256_)) {
      if (exists) remove_quiet(pending);
      if (!pending.empty()) remove_quiet(part_path_of(pending));
      phase_ = DownloadPhase::kIdle;
      bytes_done_ = 0;
      bytes_total_ = 0;
      pending_path_.clear();
      pending_size_ = 0;
      downloaded_sha256_.clear();
      last_result_.clear();
      persist_locked();
      return;
    }
  }
  // 引擎收缩前 prefetch 开关落在引擎状态文件里（updater_win.json）；
  // 下载状态文件里没有这个键时迁移一次，之后以本文件为准。
  if (!had_prefetch) {
    FILE* ef = nullptr;
    _wfopen_s(&ef, (fs::path(xiaotu::shell::app_data_dir()) /
                    fs::path(win_encoding::utf8_to_wide(xiaotu::host::kWinUpdaterStateFile)))
                       .c_str(),
              L"rb, ccs=UTF-8");
    if (ef) {
      fseek(ef, 0, SEEK_END);
      const long esz = ftell(ef);
      fseek(ef, 0, SEEK_SET);
      if (esz > 0) {
        std::string etext(static_cast<std::size_t>(esz), '\0');
        const size_t egot = fread(etext.data(), 1, etext.size(), ef);
        etext.resize(egot);
        const auto ej = nlohmann::json::parse(etext, nullptr, false);
        if (!ej.is_discarded() && ej.is_object() && ej.contains("prefetch") &&
            ej["prefetch"].is_boolean()) {
          prefetch_ = ej["prefetch"].get<bool>();
        }
      }
      fclose(ef);
    }
    persist_locked();
  }
}

bool ShellDownloader::download(const std::string& url, std::int64_t expect_size,
                               const std::string& expect_sha256,
                               const fs::path& download_dir) {
  // 窄串文件名先转宽再拼路径：URL 里出现中文文件名时不走 ANSI 代码页。
  const fs::path dest =
      download_dir / fs::path(win_encoding::utf8_to_wide(xiaotu::shell::basename_from_url(url)));
  const std::wstring dest_w = dest.wstring();
  const std::wstring part_w = dest_w + L".part";

  // 占位：只有 IDLE 才允许进入下载（重入直接拒绝）。phase_ 是原子量，
  // 先占位再做事，锁外完成文件检查与哈希（大文件哈希不能挡 status_patch）。
  DownloadPhase expected = DownloadPhase::kIdle;
  if (!phase_.compare_exchange_strong(expected, DownloadPhase::kRunning)) return false;

  // 复用判定（规则 2 等价物）：存在 + 大小 + sha 一致 → 直接置 DONE。
  std::error_code ec;
  const bool exists = fs::exists(dest, ec);
  std::int64_t actual_size = 0;
  if (exists) {
    const auto sz = fs::file_size(dest, ec);
    if (!ec) actual_size = static_cast<std::int64_t>(sz);
  }
  std::string actual_sha;
  if (exists && !expect_sha256.empty()) actual_sha = sha256_file(dest_w);
  if (xiaotu::shell::download_reusable(exists, actual_size, expect_size, actual_sha,
                                       expect_sha256)) {
    std::lock_guard<std::mutex> lock(mutex_);
    phase_ = DownloadPhase::kDone;
    bytes_done_ = expect_size > 0 ? expect_size : actual_size;
    bytes_total_ = bytes_done_;
    pending_path_ = win_encoding::path_to_utf8(dest);
    pending_size_ = bytes_done_;
    downloaded_sha256_ = expect_sha256;
    last_result_ = "DOWNLOADED";
    last_error_.clear();
    persist_locked();
    return true;
  }

  {
    std::lock_guard<std::mutex> lock(mutex_);
    cancel_flag_ = false;
    bytes_done_ = 0;
    bytes_total_ = expect_size;
    pending_path_.clear();
    pending_size_ = 0;
    downloaded_sha256_.clear();
    last_result_ = "DOWNLOAD_STARTED";
    last_error_.clear();
    persist_locked();  // 规则 4：进入下载即落盘一次
  }

  // 规则 3：先清掉上次崩溃留下的 dest / dest.part。
  remove_quiet(dest);
  remove_quiet(part_path_of(dest));

  FILE* f = nullptr;
  _wfopen_s(&f, part_w.c_str(), L"wb");
  if (!f) {
    std::lock_guard<std::mutex> lock(mutex_);
    phase_ = DownloadPhase::kFailed;
    last_result_ = "DOWNLOAD_FAILED";
    last_error_ = "FILE_OPEN";
    persist_locked();
    return false;
  }
  std::int64_t downloaded = 0;
  std::int64_t total = 0;
  std::int64_t last_persist_epoch = -1;
  std::string body_unused;  // 逐块写文件，不累积
  std::string code, detail;
  const auto on_chunk = [&](const std::string& chunk) -> bool {
    if (cancel_flag_.load()) return false;
    fwrite(chunk.data(), 1, chunk.size(), f);
    downloaded += static_cast<std::int64_t>(chunk.size());
    // 进度节流落盘：内存进度照常更新，同一秒内不重复写盘。
    const auto now_epoch = static_cast<std::int64_t>(::GetTickCount64() / 1000);
    std::lock_guard<std::mutex> lock(mutex_);
    bytes_done_ = downloaded;
    if (total > 0) bytes_total_ = total;
    if (xiaotu::shell::should_persist_progress(now_epoch, last_persist_epoch)) {
      last_persist_epoch = now_epoch;
      persist_locked();
    }
    return true;
  };
  const bool ok = winhttp_get(url, body_unused, code, detail, &total, on_chunk);
  fclose(f);
  if (total > 0) {
    std::lock_guard<std::mutex> lock(mutex_);
    bytes_total_ = total;
  }
  if (!ok) {
    // 规则 3：失败/取消必须删掉半截文件。
    remove_quiet(part_w);
    const bool canceled = cancel_flag_.load();
    std::lock_guard<std::mutex> lock(mutex_);
    bytes_done_ = 0;
    // 与旧引擎一致：取消也记 FAILED 可立即重下；kCanceled 只用于落盘恢复口径。
    phase_ = DownloadPhase::kFailed;
    last_result_ = canceled ? "CANCELED" : "DOWNLOAD_FAILED";
    if (!canceled) last_error_ = code + (detail.empty() ? "" : ":" + detail);
    persist_locked();
    return false;
  }
  remove_quiet(dest);
  if (_wrename(part_w.c_str(), dest_w.c_str()) != 0) {
    remove_quiet(part_w);
    std::lock_guard<std::mutex> lock(mutex_);
    phase_ = DownloadPhase::kFailed;
    last_result_ = "DOWNLOAD_FAILED";
    last_error_ = "RENAME_FAILED";
    persist_locked();
    return false;
  }

  // 下载完成后校验（规则 2 等价物）：存在 + 大小 + SHA256。
  // 复用 ec / actual_size / actual_sha（下载前复用检查已声明，同名重定义会 C2086）。
  actual_sha = sha256_file(dest_w);
  ec.clear();
  const auto sz = fs::file_size(dest, ec);
  actual_size = ec ? 0 : static_cast<std::int64_t>(sz);
  if (!xiaotu::shell::download_reusable(true, actual_size, expect_size, actual_sha,
                                        expect_sha256)) {
    remove_quiet(dest);
    std::lock_guard<std::mutex> lock(mutex_);
    phase_ = DownloadPhase::kFailed;
    last_result_ = "VERIFY_FAILED";
    last_error_ = expect_sha256.empty() ? "SIZE_MISMATCH" : "SHA256_MISMATCH";
    persist_locked();
    return false;
  }

  std::lock_guard<std::mutex> lock(mutex_);
  phase_ = DownloadPhase::kDone;
  pending_path_ = win_encoding::path_to_utf8(dest);
  pending_size_ = expect_size > 0 ? expect_size : actual_size;
  bytes_done_ = pending_size_;
  bytes_total_ = pending_size_;
  downloaded_sha256_ = expect_sha256;
  last_result_ = "DOWNLOADED";
  last_error_.clear();
  persist_locked();
  return true;
}

void ShellDownloader::cancel() { cancel_flag_ = true; }

std::string ShellDownloader::last_result() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return last_result_;
}

std::string ShellDownloader::last_error() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return last_error_;
}

void ShellDownloader::set_prefetch(bool v) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (prefetch_ == v) return;
  prefetch_ = v;
  persist_locked();
}

bool ShellDownloader::prefetch() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return prefetch_;
}

void ShellDownloader::sync_with_manifest(bool have_pending, const std::string& manifest_sha256) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (phase_.load() != DownloadPhase::kDone) return;
  // 规则 1 承接：清单上已没有这个待更新版本（装完/跳过/无更新），
  // 或清单 sha 变化（新包已发布）→ 删旧文件重置。
  if (!have_pending || (!downloaded_sha256_.empty() && downloaded_sha256_ != manifest_sha256)) {
    if (!pending_path_.empty()) {
      remove_quiet(fs::path(win_encoding::utf8_to_wide(pending_path_)));
    }
    phase_ = DownloadPhase::kIdle;
    bytes_done_ = 0;
    bytes_total_ = 0;
    pending_path_.clear();
    pending_size_ = 0;
    downloaded_sha256_.clear();
    last_result_.clear();
    last_error_.clear();
    persist_locked();
  }
}

void ShellDownloader::status_patch(nlohmann::json& j) const {
  std::lock_guard<std::mutex> lock(mutex_);
  // prefetch 开关由壳产出（引擎不再携带）；引擎态与下载态合并后始终存在。
  j["prefetch"] = prefetch_;
  const auto phase = phase_.load();
  if (phase == DownloadPhase::kIdle) return;  // 引擎状态为准
  switch (phase) {
    case DownloadPhase::kRunning:
      j["state"] = "DOWNLOADING";
      break;
    case DownloadPhase::kDone:
      j["state"] = "DONE";
      break;
    case DownloadPhase::kFailed:
      j["state"] = "FAILED";
      break;
    default:
      return;
  }
  j["bytes_done"] = bytes_done_;
  j["bytes_total"] = bytes_total_;
  j["pending_path"] = pending_path_;
  j["pending_size"] = pending_size_;
  if (!last_result_.empty()) j["last_result"] = last_result_;
}

int keep_history_from_env() {
  constexpr int kDefault = 1;
  constexpr int kMax = 20;
  wchar_t raw[16] = {};
  const DWORD len = GetEnvironmentVariableW(L"XIAOTU_SHELL_DOWNLOAD_KEEP_HISTORY", raw,
                                            static_cast<DWORD>(sizeof(raw) / sizeof(raw[0])));
  if (len == 0 || len >= sizeof(raw) / sizeof(raw[0])) return kDefault;
  int value = _wtoi(raw);
  if (value < 0) value = 0;
  if (value > kMax) value = kMax;
  return value;
}

bool ShellDownloader::prune_downloads(const fs::path& download_dir, int keep_history) {
  // 目录遍历/规范化的增量操作理论上会抛（项被占用、权限变化等）。清理只是
  // 启动期兜底，任何异常都只能记日志，绝不能把壳的启动/安装一起带走。
  try {
    std::string pending_path;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (phase_.load() == DownloadPhase::kRunning) {
        log_info("更新：下载进行中，跳过 downloads 目录清理");
        return false;
      }
      if (state_corrupt_) {
        log_warn("更新：updater_download.json 损坏，跳过 downloads 目录清理");
        return false;
      }
      pending_path = pending_path_;
    }

    std::error_code ec;
    const fs::path dir = fs::absolute(download_dir, ec);
    if (ec) {
      log_warn("更新：downloads 目录路径解析失败，跳过清理：" + ec.message());
      return false;
    }
    if (!fs::is_directory(dir, ec) || ec) return false;  // 首次运行尚无目录

    // pending_path 可信性校验：只允许 downloads 目录的直接子项。越界时整轮跳过，
    // 绝不按记录去删目录外的任意路径。
    fs::path pending_file;
    if (!pending_path.empty()) {
      const fs::path recorded = win_encoding::path_from_utf8(pending_path);
      const fs::path recorded_norm = fs::weakly_canonical(recorded, ec);
      const fs::path dir_norm = fs::weakly_canonical(dir, ec);
      if (ec || _wcsicmp(recorded_norm.parent_path().c_str(), dir_norm.c_str()) != 0) {
        log_warn("更新：pending_path 不在 downloads 目录内，跳过清理：" + pending_path);
        return false;
      }
      pending_file = recorded_norm.filename();
    }

    std::vector<xiaotu::shell::DownloadDirEntry> entries;
    fs::directory_iterator it(dir, ec);
    if (ec) {
      log_warn("更新：读取 downloads 目录失败，跳过清理：" + ec.message());
      return false;
    }
    for (const auto& item : it) {
      std::error_code item_ec;
      xiaotu::shell::DownloadDirEntry entry;
      entry.name = win_encoding::wide_to_utf8(item.path().filename().wstring());
      entry.is_directory = item.is_directory(item_ec);
      if (!entry.is_directory && !item_ec) entry.mtime_epoch = file_mtime_epoch(item.path());
      entries.push_back(std::move(entry));
    }

    const std::string pending_name =
        pending_file.empty() ? std::string() : win_encoding::wide_to_utf8(pending_file.wstring());
    const auto plan =
        xiaotu::shell::plan_download_retention(entries, pending_name, keep_history);

    int removed = 0;
    int failed = 0;
    for (const auto& name : plan.remove) {
      std::error_code remove_ec;
      const fs::path target = dir / win_encoding::path_from_utf8(name);
      if (fs::remove(target, remove_ec)) {
        ++removed;
        log_info("更新：downloads 目录清理，删除 " + name);
      } else if (remove_ec) {
        ++failed;  // 失败只记日志：清理不能阻断启动或安装
        log_warn("更新：downloads 目录清理失败（" + name + "）：" + remove_ec.message());
      }
    }
    log_info("更新：downloads 目录清理完成：保留 " + std::to_string(plan.keep.size()) +
             " 项，删除 " + std::to_string(removed) + " 项" +
             (failed > 0 ? "，失败 " + std::to_string(failed) + " 项" : "") +
             "（历史包保留最近 " + std::to_string(keep_history) + " 个）");
    return true;
  } catch (const std::exception& e) {
    log_warn(std::string("更新：downloads 目录清理异常，已跳过：") + e.what());
    return false;
  } catch (...) {
    log_warn("更新：downloads 目录清理异常，已跳过");
    return false;
  }
}

}  // namespace xiaotu::updater
