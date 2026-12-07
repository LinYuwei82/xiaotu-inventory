// 小兔进销存 Windows 桌面壳：拉起同目录 xiaotu-server.exe，并用 WebView2 显示。
// 各职责实现见 shell_win_internal.h 对应的 server/webview/native_io/update 单元。

#include <windows.h>

#include <shellapi.h>

#include <cstdlib>
#include <filesystem>
#include <string>

#include "shell_log.h"
#include "shell_paths.h"
#include "shell_win_internal.h"
#include "update_guard.h"
#include "updater_win.h"
#include "window_state.h"
#include "win_encoding/encoding.h"
#include "xiaotu/log.h"
#include "xiaotu/update.h"

namespace {

using namespace xiaotu::win;

bool parse_timeout_seconds(const wchar_t* text, UINT* out_ms) {
  if (!text || !*text) return false;
  wchar_t* end = nullptr;
  const long value = wcstol(text, &end, 10);
  if (end == text || *end != L'\0') return false;
  if (value <= 0 || value > static_cast<long>(kMaxStartupTimeoutMs / 1000)) return false;
  const UINT ms = static_cast<UINT>(value) * 1000;
  if (ms < kMinStartupTimeoutMs) return false;
  *out_ms = ms;
  return true;
}

// 优先级：--startup-timeout <秒> > XIAOTU_SHELL_STARTUP_TIMEOUT > 默认 30 秒。
void resolve_startup_timeout() {
  UINT ms = 0;
  wchar_t env[32] = {};
  const DWORD length = GetEnvironmentVariableW(L"XIAOTU_SHELL_STARTUP_TIMEOUT", env, 32);
  if (length > 0 && length < 32 && parse_timeout_seconds(env, &ms)) {
    g_startup_timeout_ms = ms;
  }

  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (!argv) return;
  for (int i = 1; i < argc; ++i) {
    if (wcscmp(argv[i], L"--startup-timeout") == 0 && i + 1 < argc) {
      if (parse_timeout_seconds(argv[i + 1], &ms)) {
        g_startup_timeout_ms = ms;
      } else {
        std::wstring message = L"--startup-timeout 参数无效：";
        message += argv[i + 1];
        message += L"\n应为 1–600 的秒数，已沿用当前值 " +
                   std::to_wstring(g_startup_timeout_ms / 1000) + L" 秒。";
        MessageBoxW(nullptr, message.c_str(), kWindowTitle, MB_OK | MB_ICONWARNING);
      }
      ++i;
    }
  }
  LocalFree(argv);
}

// 第二个实例：把已有窗口提到前台后退出。
bool activate_existing_instance() {
  HWND existing = FindWindowW(kWindowClass, nullptr);
  if (!existing) return false;
  ShowWindow(existing, IsIconic(existing) ? SW_RESTORE : SW_SHOW);
  SetForegroundWindow(existing);
  return true;
}

struct UpdateCommandLine {
  bool guide_forced = false;
  bool watchdog = false;
  DWORD parent_pid = 0;
};

// 看门狗模式不建窗口、不抢单实例互斥体；普通启动记住手动安装引导参数。
UpdateCommandLine parse_update_command_line() {
  UpdateCommandLine parsed;
  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (!argv) return parsed;
  for (int i = 1; i < argc; ++i) {
    if (_wcsicmp(argv[i], L"--update-failed-guide") == 0) parsed.guide_forced = true;
    if (_wcsicmp(argv[i], L"--update-watchdog") == 0) {
      parsed.watchdog = true;
      if (i + 1 < argc) parsed.parent_pid = static_cast<DWORD>(_wtoi(argv[i + 1]));
    }
  }
  LocalFree(argv);
  return parsed;
}

void initialize_logging() {
  const std::wstring logs_dir = xiaotu::shell::app_data_dir() + L"\\logs";
  xiaotu::shell::ensure_directory(logs_dir);
  xiaotu::init_logging(xiaotu::LogOptions{
      .directory = std::filesystem::path(win_encoding::wide_to_utf8(logs_dir)),
      .file_name = "shell.log"});
}

ATOM register_window_class(HINSTANCE instance) {
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.style = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = window_proc;
  wc.hInstance = instance;
  // 资源 ID 1 是 version.rc.in 里 "1 ICON" 嵌进去的那份图标。
  wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
  // LoadImageW 按 SM_CXSMICON/SM_CYSMICON 取小图标，避免复用大图标后模糊。
  wc.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                             GetSystemMetrics(SM_CXSMICON),
                                             GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
  wc.lpszClassName = kWindowClass;
  return RegisterClassExW(&wc);
}

void show_initial_window(HINSTANCE instance, int show) {
  // 恢复上次的窗口位置与大小；越界时由 window_state 回落到默认值。
  const xiaotu::shell::WindowState placement = xiaotu::shell::load_window_state();
  int x = CW_USEDEFAULT;
  int y = CW_USEDEFAULT;
  int width = kDefaultWidth;
  int height = kDefaultHeight;
  if (placement.valid) {
    x = placement.rc.left;
    y = placement.rc.top;
    width = placement.rc.right - placement.rc.left;
    height = placement.rc.bottom - placement.rc.top;
  }

  g_app.hwnd = CreateWindowExW(0, kWindowClass, kWindowTitle, WS_OVERLAPPEDWINDOW, x, y,
                               width, height, nullptr, nullptr, instance, nullptr);
  if (!g_app.hwnd) return;
  if (placement.valid && placement.maximized) {
    ShowWindow(g_app.hwnd, SW_SHOWMAXIMIZED);
  } else {
    ShowWindow(g_app.hwnd, show == 0 ? SW_SHOWNORMAL : show);
  }
  UpdateWindow(g_app.hwnd);
  xiaotu::shell::boot_log(L"窗口已显示");
}

int fail_startup(const wchar_t* message) {
  MessageBoxW(nullptr, message, kWindowTitle, MB_OK | MB_ICONERROR);
  CoUninitialize();
  return 1;
}

void start_update_bridge() {
  // v2 清单 <product>/updates/<channel>/shell/manifest.json 只描述壳。
  // XIAOTU_UPDATE_URL 环境变量覆盖清单地址（本地端到端测试用）。
  std::string url = "https://dl.xiaotu.online/xiaotu/updates/stable/shell/manifest.json";
  if (const char* env = getenv("XIAOTU_UPDATE_URL"); env && *env) url = env;
  xiaotu::updater::UpdaterWin::instance().start(url, "stable");
}

int run_instance(HINSTANCE instance, int show, bool guide_forced) {
  if (!register_window_class(instance)) return fail_startup(L"注册窗口类失败。");
  show_initial_window(instance, show);
  if (!g_app.hwnd) return fail_startup(L"创建窗口失败。");

  std::wstring error;
  if (!launch_server(&error)) {
    xiaotu::shell::boot_log(L"server启动失败");
    report_handoff_failure(L"启动 xiaotu-server.exe 失败");
    show_error(error);
    DestroyWindow(g_app.hwnd);
    CoUninitialize();
    return 1;
  }
  xiaotu::shell::boot_log(L"server已拉起");

  // 先建 WebView2 再等地址：环境初始化与子进程启动并行，缩短首屏时间。
  if (!init_webview()) {
    report_handoff_failure(L"WebView2 初始化失败");
    DestroyWindow(g_app.hwnd);
    CoUninitialize();
    return 1;
  }
  xiaotu::shell::boot_log(L"WebView2初始化已发起");

  start_reader();
  start_handoff_ready_watch();
  xiaotu::shell::clear_update_handoff_if_applied(
      static_cast<int>(xiaotu::current_build_number()));
  PostMessageW(g_app.hwnd, kMsgUpdateGuide, guide_forced ? 1 : 0, 0);
  SetTimer(g_app.hwnd, kTimerStartup, g_startup_timeout_ms, nullptr);
  if (getenv("XIAOTU_SHELL_UI_HEARTBEAT") != nullptr) {
    SetTimer(g_app.hwnd, kTimerUiHeartbeat, 250, nullptr);
  }
  start_update_bridge();
  return 0;
}

int run_message_loop() {
  MSG msg{};
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }

  if (g_instance_mutex) {
    CloseHandle(g_instance_mutex);
    g_instance_mutex = nullptr;
  }
  CoUninitialize();
  return static_cast<int>(msg.wParam);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
  xiaotu::shell::boot_log_init();
  xiaotu::shell::boot_log(L"WinMain入口");
  // 更新模块日志与 server 分文件（shell.log），避免两个进程轮转同一 app.log 竞态。
  initialize_logging();

  const UpdateCommandLine command_line = parse_update_command_line();
  if (command_line.watchdog) {
    const bool ok = xiaotu::shell::run_update_watchdog(
        xiaotu::shell::exe_directory() + L"\\xiaotu-shell.exe", command_line.parent_pid);
    return ok ? 0 : 1;
  }

  SetProcessDPIAware();
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  resolve_startup_timeout();

  // 单实例：Local\ 按登录会话隔离；已有实例时提前当前窗口后退出。
  g_instance_mutex = CreateMutexW(nullptr, TRUE, kInstanceMutexName);
  if (g_instance_mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
    activate_existing_instance();
    CloseHandle(g_instance_mutex);
    g_instance_mutex = nullptr;
    CoUninitialize();
    return 0;
  }

  const int startup_result = run_instance(instance, show, command_line.guide_forced);
  if (startup_result != 0) return startup_result;
  return run_message_loop();
}
