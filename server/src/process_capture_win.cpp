#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

#include "process_capture_internal.h"

namespace xiaotu::process_detail {
namespace {

std::wstring utf8_to_wide(const std::string& value) {
  if (value.empty()) return {};
  const int length = ::MultiByteToWideChar(CP_UTF8, 0, value.data(),
                                           static_cast<int>(value.size()), nullptr, 0);
  if (length <= 0) return {};
  std::wstring wide(static_cast<std::size_t>(length), L'\0');
  ::MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), wide.data(),
                        length);
  return wide;
}

std::string wide_to_utf8(const std::wstring& value) {
  if (value.empty()) return {};
  const int length = ::WideCharToMultiByte(CP_UTF8, 0, value.data(),
                                          static_cast<int>(value.size()), nullptr, 0, nullptr,
                                          nullptr);
  if (length <= 0) return {};
  std::string text(static_cast<std::size_t>(length), '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), text.data(),
                        length, nullptr, nullptr);
  return text;
}

// 调用方必须先保存 GetLastError：FormatMessageW 自身会改写 last-error。
std::string windows_error_text(DWORD code) {
  wchar_t* buffer = nullptr;
  const DWORD length = ::FormatMessageW(
      FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
          FORMAT_MESSAGE_IGNORE_INSERTS,
      nullptr, code, 0, reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
  if (length == 0 || buffer == nullptr) return {};
  std::wstring wide(buffer, length);
  ::LocalFree(buffer);
  while (!wide.empty() && (wide.back() == L'\r' || wide.back() == L'\n' ||
                           wide.back() == L' ' || wide.back() == L'\t')) {
    wide.pop_back();
  }
  return clean_windows_error_message(wide_to_utf8(wide));
}

// 按 CommandLineToArgvW 规则处理反斜杠和引号，保留含空格/引号的路径。
std::wstring quote_windows_arg(const std::wstring& value) {
  if (!value.empty() && value.find_first_of(L" \t\n\v\"") == std::wstring::npos) return value;
  std::wstring quoted = L"\"";
  std::size_t index = 0;
  while (true) {
    std::size_t backslashes = 0;
    while (index < value.size() && value[index] == L'\\') {
      ++index;
      ++backslashes;
    }
    if (index == value.size()) {
      quoted.append(backslashes * 2, L'\\');
      break;
    }
    if (value[index] == L'"') {
      quoted.append(backslashes * 2 + 1, L'\\');
    } else {
      quoted.append(backslashes, L'\\');
    }
    quoted.push_back(value[index]);
    ++index;
  }
  quoted.push_back(L'"');
  return quoted;
}

bool is_batch_script(const std::string& path) {
  std::string extension = path;
  const std::size_t dot = extension.find_last_of('.');
  if (dot != std::string::npos) extension = extension.substr(dot);
  std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char ch) {
    return static_cast<char>(std::tolower(ch));
  });
  return extension == ".bat" || extension == ".cmd";
}

// PeekNamedPipe 无数据时短暂休眠，以便响应取消；写端全部关闭后退出。
std::string read_pipe(HANDLE pipe, const std::atomic<bool>* cancel, bool& canceled) {
  std::string text;
  char buffer[4096];
  while (true) {
    DWORD available = 0;
    if (::PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr) == FALSE) break;
    if (available > 0) {
      const DWORD want = available < sizeof(buffer) ? available : static_cast<DWORD>(sizeof(buffer));
      DWORD read = 0;
      if (::ReadFile(pipe, buffer, want, &read, nullptr) == FALSE || read == 0) break;
      text.append(buffer, read);
      continue;
    }
    if (cancel != nullptr && cancel->load()) {
      canceled = true;
      return text;
    }
    ::Sleep(50);
  }
  return text;
}

std::wstring resolve_application(const std::string& program, std::wstring& command_line) {
  std::wstring application = utf8_to_wide(program);
  if (is_batch_script(program)) {
    wchar_t comspec[MAX_PATH] = {};
    const DWORD length = ::GetEnvironmentVariableW(L"ComSpec", comspec, MAX_PATH);
    application = (length > 0 && length < MAX_PATH)
                      ? std::wstring(comspec)
                      : std::wstring(L"C:\\Windows\\System32\\cmd.exe");
    command_line = quote_windows_arg(application) + L" /c \"" + command_line + L"\"";
  } else if (application.find_first_of(L"\\/") == std::wstring::npos) {
    // lpApplicationName 传纯文件名不会走 PATH 搜索，先解析为绝对路径。
    wchar_t resolved[MAX_PATH * 4] = {};
    const DWORD length =
        ::SearchPathW(nullptr, application.c_str(), L".exe", MAX_PATH * 4, resolved, nullptr);
    if (length > 0 && length < MAX_PATH * 4) application.assign(resolved, length);
  }
  return application;
}

bool create_child(const std::wstring& application, std::wstring& command_line,
                  HANDLE& read_pipe_handle, PROCESS_INFORMATION& process, DWORD& create_error) {
  SECURITY_ATTRIBUTES inherit{};
  inherit.nLength = sizeof(inherit);
  inherit.bInheritHandle = TRUE;
  HANDLE write_pipe = INVALID_HANDLE_VALUE;
  if (::CreatePipe(&read_pipe_handle, &write_pipe, &inherit, 0) == FALSE) return false;
  ::SetHandleInformation(read_pipe_handle, HANDLE_FLAG_INHERIT, 0);

  // stdin 绑定 NUL，避免无控制台宿主把无效句柄传给子进程。
  HANDLE null_device = ::CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                     &inherit, OPEN_EXISTING, 0, nullptr);
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  startup.dwFlags = STARTF_USESTDHANDLES;
  startup.hStdInput = null_device;
  startup.hStdOutput = write_pipe;
  startup.hStdError = write_pipe;

  const BOOL created = ::CreateProcessW(
      application.c_str(), &command_line[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
      nullptr, &startup, &process);
  create_error = ::GetLastError();
  ::CloseHandle(write_pipe);
  if (null_device != INVALID_HANDLE_VALUE) ::CloseHandle(null_device);
  return created != FALSE;
}

}  // namespace

ProcessResult run_platform_process(const std::string& program,
                                   const std::vector<std::string>& args,
                                   const std::atomic<bool>* cancel) {
  ProcessResult result;
  std::wstring command_line = quote_windows_arg(utf8_to_wide(program));
  for (const std::string& arg : args) {
    command_line += L' ';
    command_line += quote_windows_arg(utf8_to_wide(arg));
  }
  const std::wstring application = resolve_application(program, command_line);

  HANDLE pipe_read = INVALID_HANDLE_VALUE;
  PROCESS_INFORMATION process{};
  DWORD create_error = ERROR_SUCCESS;
  if (!create_child(application, command_line, pipe_read, process, create_error)) {
    if (pipe_read != INVALID_HANDLE_VALUE) ::CloseHandle(pipe_read);
    if (create_error == ERROR_SUCCESS) {
      result.error = "无法创建输出管道";
    } else {
      const std::string detail = windows_error_text(create_error);
      result.error = "无法启动程序（系统错误 " + std::to_string(create_error) +
                     (detail.empty() ? std::string() : "：" + detail) + "）";
    }
    return result;
  }

  result.started = true;
  bool canceled = false;
  result.output = read_pipe(pipe_read, cancel, canceled);
  ::CloseHandle(pipe_read);
  if (canceled) ::TerminateProcess(process.hProcess, 1);
  ::WaitForSingleObject(process.hProcess, INFINITE);

  DWORD exit_code = 1;
  const BOOL status_ok = ::GetExitCodeProcess(process.hProcess, &exit_code);
  const DWORD status_error = status_ok ? ERROR_SUCCESS : ::GetLastError();
  ::CloseHandle(process.hThread);
  ::CloseHandle(process.hProcess);
  result.canceled = canceled;
  if (!status_ok) {
    result.error = "无法获取子进程退出状态（系统错误 " + std::to_string(status_error) + "）";
    return result;
  }
  result.collected = true;
  result.exit_code = static_cast<int>(exit_code);
  return result;
}

}  // namespace xiaotu::process_detail
#endif
