// WinHTTP 清单/安装包 GET 与 BCrypt SHA256。
// 从 update_downloader.cpp 拆出，供清单拉取、下载和安装前复核共用。

#include "update_downloader.h"

#include <windows.h>

#include <bcrypt.h>
#include <winhttp.h>

#include <cstdio>
#include <exception>
#include <string>
#include <vector>

// winhttp/bcrypt 由 shell/win/CMakeLists.txt 统一链接，不用 MSVC 专有 pragma。

namespace xiaotu::updater {
namespace {

struct ParsedUrl {
  std::wstring host;
  std::wstring path;
  bool https = false;
  INTERNET_PORT port = INTERNET_DEFAULT_HTTP_PORT;
};

void close_handles(HINTERNET request, HINTERNET connect, HINTERNET session) {
  if (request) WinHttpCloseHandle(request);
  if (connect) WinHttpCloseHandle(connect);
  if (session) WinHttpCloseHandle(session);
}

ParsedUrl parse_url(const std::string& url) {
  std::string host = url;
  auto pos = host.find("://");
  if (pos != std::string::npos) host = host.substr(pos + 3);
  std::string path = "/";
  auto slash = host.find('/');
  if (slash != std::string::npos) {
    path = host.substr(slash);
    host = host.substr(0, slash);
  }

  ParsedUrl parsed;
  parsed.https = url.find("https://") == 0;
  parsed.port = parsed.https ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT;
  // 允许 URL 显式带端口（本地端到端测试用 http://127.0.0.1:18089/...）；
  // WinHttpConnect 的端口参数与主机名分开传，主机名里不能带冒号。
  if (host.find(':') != std::string::npos && host.find(']') == std::string::npos) {
    const auto colon = host.rfind(':');
    try {
      const int port = std::stoi(host.substr(colon + 1));
      if (port > 0 && port <= 65535) {
        parsed.port = static_cast<INTERNET_PORT>(port);
        host = host.substr(0, colon);
      }
    } catch (const std::exception&) {
      // 非数字端口：保留原样，让 WinHTTP 报出明确错误。
    }
  }
  parsed.host.assign(host.begin(), host.end());
  parsed.path.assign(path.begin(), path.end());
  return parsed;
}

HINTERNET open_session() {
  HINTERNET session = WinHttpOpen(L"XiaotuShell/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                 WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session) return nullptr;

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
  return session;
}

bool open_request(const ParsedUrl& url, HINTERNET session, HINTERNET* connect,
                  HINTERNET* request, std::string& err_code, std::string& err_detail) {
  *connect = WinHttpConnect(session, url.host.c_str(), url.port, 0);
  if (!*connect) {
    WinHttpCloseHandle(session);
    err_code = "HTTP_CONNECT_FAILED";
    err_detail = std::to_string(GetLastError());
    return false;
  }
  *request = WinHttpOpenRequest(*connect, L"GET", url.path.c_str(), nullptr,
                                WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                url.https ? WINHTTP_FLAG_SECURE : 0);
  if (!*request) {
    WinHttpCloseHandle(*connect);
    WinHttpCloseHandle(session);
    err_code = "HTTP_REQUEST_FAILED";
    err_detail = std::to_string(GetLastError());
    return false;
  }
  return true;
}

enum class BodyResult { complete, read_failed, canceled };

BodyResult read_body(HINTERNET request, std::string& out_body,
                     const std::function<bool(const std::string& chunk)>& on_chunk) {
  std::vector<char> chunk_buf(64 * 1024);
  for (;;) {
    DWORD got = 0;
    if (!WinHttpReadData(request, chunk_buf.data(), static_cast<DWORD>(chunk_buf.size()), &got)) {
      // 读失败不能当成正常结束：否则会写出截断的安装包，
      // 最后以 SHA256 不符收场，掩盖真正的网络错误。
      return BodyResult::read_failed;
    }
    if (got == 0) return BodyResult::complete;
    if (on_chunk) {
      if (!on_chunk(std::string(chunk_buf.data(), got))) return BodyResult::canceled;
    } else {
      // 只有拉清单（无分块回调）才在内存里攒；下载安装包时逐块写盘，
      // 不能再整包复制进内存（100MB+ 的包会占两份）。
      out_body.append(chunk_buf.data(), got);
    }
  }
}

bool hash_file_contents(FILE* file, BCRYPT_HASH_HANDLE hash) {
  std::vector<char> buf(64 * 1024);
  size_t n = 0;
  while ((n = fread(buf.data(), 1, buf.size(), file)) > 0) {
    BCryptHashData(hash, reinterpret_cast<PUCHAR>(buf.data()), static_cast<ULONG>(n), 0);
  }
  fclose(file);
  return true;
}

bool receive_status(HINTERNET request, DWORD* status) {
  const bool ok = WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                     WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                  WinHttpReceiveResponse(request, nullptr);
  DWORD status_size = sizeof(*status);
  WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                      WINHTTP_HEADER_NAME_BY_INDEX, status, &status_size,
                      WINHTTP_NO_HEADER_INDEX);
  return ok && *status < 400;
}

void read_content_length(HINTERNET request, std::int64_t* total_bytes) {
  DWORD content_len = 0;
  DWORD cl_size = sizeof(content_len);
  WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                      WINHTTP_HEADER_NAME_BY_INDEX, &content_len, &cl_size,
                      WINHTTP_NO_HEADER_INDEX);
  if (total_bytes) *total_bytes = content_len;
}

}  // namespace

bool winhttp_get(const std::string& url, std::string& out_body, std::string& err_code,
                 std::string& err_detail, std::int64_t* total_bytes,
                 const std::function<bool(const std::string& chunk)>& on_chunk) {
  const ParsedUrl parsed = parse_url(url);
  HINTERNET session = open_session();
  if (!session) {
    err_code = "HTTP_OPEN_FAILED";
    err_detail = std::to_string(GetLastError());
    return false;
  }

  HINTERNET connect = nullptr;
  HINTERNET request = nullptr;
  if (!open_request(parsed, session, &connect, &request, err_code, err_detail)) {
    return false;  // 失败分支已按旧顺序关闭 connect/session。
  }

  DWORD status = 0;
  if (!receive_status(request, &status)) {
    const DWORD last_error = GetLastError();
    char buf[160];
    snprintf(buf, sizeof(buf), "HTTP %lu (winhttp %lu)", status, last_error);
    err_code = "HTTP_ERROR";
    err_detail = buf;
    close_handles(request, connect, session);
    return false;
  }

  // 读 Content-Length（可选）
  read_content_length(request, total_bytes);

  const BodyResult body = read_body(request, out_body, on_chunk);
  close_handles(request, connect, session);
  if (body == BodyResult::canceled) {
    err_code = "CANCELED";
    err_detail = "";
    return false;
  }
  if (body == BodyResult::read_failed) {
    err_code = "HTTP_READ_FAILED";
    err_detail = std::to_string(GetLastError());
    return false;
  }
  return true;
}

std::string sha256_file(const std::wstring& path) {
  BCRYPT_ALG_HANDLE algo = nullptr;
  BCRYPT_HASH_HANDLE hash = nullptr;
  DWORD hash_len = 0;

  if (BCryptOpenAlgorithmProvider(&algo, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return "";
  DWORD cb = 0;
  // 拿不到摘要长度就不能继续，否则会按 0 字节算出一个空哈希
  if (BCryptGetProperty(algo, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hash_len),
                        sizeof(hash_len), &cb, 0) != 0 ||
      hash_len == 0) {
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
  hash_file_contents(f, hash);

  std::vector<BYTE> hash_out(hash_len);
  BCryptFinishHash(hash, hash_out.data(), hash_len, 0);

  char hex[65];
  for (DWORD i = 0; i < hash_len; ++i) snprintf(hex + i * 2, 3, "%02x", hash_out[i]);
  std::string result(hex);

  BCryptDestroyHash(hash);
  BCryptCloseAlgorithmProvider(algo, 0);
  return result;
}

}  // namespace xiaotu::updater
