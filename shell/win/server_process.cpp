#include "shell_win_internal.h"

#include <cctype>
#include <cstring>
#include <vector>

#include "endpoint.h"
#include "shell_paths.h"

namespace xiaotu::win {
namespace {

// server 子进程环境：剔除 relayup 健康交接变量（RELAYUP_*）。
// 壳更新交接时 relayup 会把 RELAYUP_HEALTH_ENDPOINT/UPDATE_ID/HEALTH_NONCE 传给新壳；
// server 作为壳的子进程若原样继承，会误以为自己是交接子进程，抢在壳之前连健康管道，
// supervisor 看到 PID/build 不匹配直接判失败并回滚。server 自己的 relayup 配置走
// XIAOTU_RELAYUP_*，不依赖这些变量。
std::vector<wchar_t> child_environment() {
  std::vector<wchar_t> block;
  LPWCH env = GetEnvironmentStringsW();
  if (!env) return block;
  for (const wchar_t* p = env; *p != L'\0'; p += wcslen(p) + 1) {
    if (_wcsnicmp(p, L"RELAYUP_", 8) == 0) continue;
    const size_t len = wcslen(p);
    block.insert(block.end(), p, p + len + 1);
  }
  block.push_back(L'\0');  // 双重 NUL 结尾
  FreeEnvironmentStringsW(env);
  return block;
}

void configure_server_job() {
  // 放进 job：壳异常退出时子进程也会被系统回收（job 只装 server 进程树）。
  // BREAKAWAY_OK 与 KILL_ON_JOB_CLOSE 并存：万一壳自身被外部 job 包裹
  // （启动器/沙箱类软件），更新触发的 setup.exe 仍可用
  // CREATE_BREAKAWAY_FROM_JOB 脱离，不被壳的退出连带处决。
  g_app.job = CreateJobObjectW(nullptr, nullptr);
  if (!g_app.job) return;
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
  info.BasicLimitInformation.LimitFlags =
      JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_BREAKAWAY_OK;
  SetInformationJobObject(g_app.job, JobObjectExtendedLimitInformation, &info, sizeof(info));
}

// 结构化握手优先：服务端写的一行 XIAOTU_ENDPOINT {...}。
// pid 必须与本次拉起的子进程一致，防止误用别的实例残留的输出。
bool extract_endpoint(const std::string& data, std::wstring* url) {
  const xiaotu::host::Endpoint endpoint = xiaotu::host::parse_endpoint(data);
  if (!endpoint.ok) return false;
  if (endpoint.pid != 0 && g_app.child != nullptr) {
    const auto child_pid = static_cast<unsigned long long>(GetProcessId(g_app.child));
    if (endpoint.pid != child_pid) return false;
  }
  *url = utf8_to_wide(endpoint.url);
  return true;
}

// 旧版服务端没有握手行时的回退：从输出里找一次性访问地址 http://.../#t=<hex>。
bool extract_url(const std::string& data, std::wstring* url) {
  const std::string marker = "/#t=";
  const size_t marker_pos = data.find(marker);
  if (marker_pos == std::string::npos) return false;
  const size_t start = data.rfind("http://", marker_pos);
  if (start == std::string::npos) return false;
  size_t end = marker_pos + marker.size();
  while (end < data.size() && isxdigit(static_cast<unsigned char>(data[end]))) ++end;
  if (end == marker_pos + marker.size()) return false;  // token 为空，继续等
  *url = utf8_to_wide(data.substr(start, end - start));
  return true;
}

void read_server_output() {
  std::string accumulated;
  bool reported = false;
  for (;;) {
    char chunk[4096];
    DWORD got = 0;
    if (!ReadFile(g_app.stdout_read, chunk, sizeof(chunk), &got, nullptr) || got == 0) break;
    accumulated.append(chunk, got);
    {
      std::lock_guard<std::mutex> lock(g_app.output_mutex);
      g_app.output_bytes.append(chunk, got);
      if (g_app.output_bytes.size() > 8192) {
        g_app.output_bytes.erase(0, g_app.output_bytes.size() - 8192);
      }
    }
    if (!reported) {
      std::wstring url;
      if (extract_endpoint(accumulated, &url) || extract_url(accumulated, &url)) {
        reported = true;
        auto* heap = new std::wstring(url);
        if (!PostMessageW(g_app.hwnd, kMsgServerUrl, 0, reinterpret_cast<LPARAM>(heap))) {
          delete heap;
        }
      }
    }
  }
  if (!g_app.stopping.load()) PostMessageW(g_app.hwnd, kMsgServerExited, 0, 0);
}

bool resolve_server_exe(std::wstring* dir, std::wstring* exe, std::wstring* error) {
  *dir = xiaotu::shell::exe_directory();
  if (dir->empty()) {
    *error = L"无法确定程序所在目录。";
    return false;
  }
  *exe = *dir + L"\\xiaotu-server.exe";
  if (GetFileAttributesW(exe->c_str()) != INVALID_FILE_ATTRIBUTES) return true;
  *error = L"与 xiaotu-shell.exe 同目录下找不到 xiaotu-server.exe。\n\n"
           L"请把壳放在服务端程序旁边（例如解压后的分发包目录）再运行。";
  return false;
}

}  // namespace

bool launch_server(std::wstring* error) {
  std::wstring dir, exe;
  if (!resolve_server_exe(&dir, &exe, error)) return false;

  SECURITY_ATTRIBUTES security{};
  security.nLength = sizeof(security);
  security.bInheritHandle = TRUE;

  HANDLE read_end = nullptr;
  HANDLE write_end = nullptr;
  if (!CreatePipe(&read_end, &write_end, &security, 0)) {
    *error = L"创建输出管道失败。";
    return false;
  }
  SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);

  HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
                           OPEN_EXISTING, 0, nullptr);
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  startup.wShowWindow = SW_HIDE;
  startup.hStdInput = nul;
  startup.hStdOutput = write_end;
  startup.hStdError = write_end;

  PROCESS_INFORMATION process{};
  std::wstring command_line = L"\"" + exe + L"\"";
  std::vector<wchar_t> command(command_line.begin(), command_line.end());
  command.push_back(L'\0');

  // CREATE_NO_WINDOW：不闪控制台窗口；CREATE_NEW_PROCESS_GROUP 便于以后加优雅退出。
  // 显式传环境块（CREATE_UNICODE_ENVIRONMENT）：见 child_environment 的交接隔离说明。
  std::vector<wchar_t> environment = child_environment();
  const BOOL ok = CreateProcessW(
      exe.c_str(), command.data(), nullptr, nullptr, TRUE,
      CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | CREATE_UNICODE_ENVIRONMENT,
      environment.empty() ? nullptr : environment.data(), dir.c_str(), &startup, &process);
  CloseHandle(write_end);
  if (nul != INVALID_HANDLE_VALUE && nul != nullptr) CloseHandle(nul);

  if (!ok) {
    CloseHandle(read_end);
    *error = L"启动 xiaotu-server.exe 失败（错误码 " + std::to_wstring(GetLastError()) + L"）。";
    return false;
  }

  CloseHandle(process.hThread);
  g_app.child = process.hProcess;
  g_app.stdout_read = read_end;
  configure_server_job();
  if (g_app.job) AssignProcessToJobObject(g_app.job, process.hProcess);
  return true;
}

void start_reader() { g_app.reader = std::thread(read_server_output); }

void shutdown_child() {
  g_app.stopping.store(true);
  if (g_app.job) {
    // KILL_ON_JOB_CLOSE：关闭 job 句柄会带走子进程及其可能的子进程。
    CloseHandle(g_app.job);
    g_app.job = nullptr;
  }
  if (g_app.child) {
    const DWORD wait = WaitForSingleObject(g_app.child, 0);
    if (wait == WAIT_TIMEOUT) {
      TerminateProcess(g_app.child, 0);
      WaitForSingleObject(g_app.child, 3000);
    }
    CloseHandle(g_app.child);
    g_app.child = nullptr;
  }
  if (g_app.stdout_read) {
    CloseHandle(g_app.stdout_read);  // 让读线程的 ReadFile 返回
    g_app.stdout_read = nullptr;
  }
  if (g_app.reader.joinable()) g_app.reader.join();
}

}  // namespace xiaotu::win
