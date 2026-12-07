#include "shell_win_internal.h"

#include <memory>

#include "shell_log.h"
#include "update_guard.h"
#include "window_state.h"

namespace xiaotu::win {
namespace {

void handle_server_url(HWND hwnd, LPARAM lparam) {
  std::unique_ptr<std::wstring> url(reinterpret_cast<std::wstring*>(lparam));
  if (!url) return;
  xiaotu::shell::boot_log(L"拿到访问地址");
  KillTimer(hwnd, kTimerStartup);
  navigate_when_ready(*url);
}

void handle_server_exited(HWND hwnd) {
  // 无论是否已导航都记退出码：已导航后服务端崩溃同样需要排错线索。
  DWORD code = 0;
  if (g_app.child) GetExitCodeProcess(g_app.child, &code);
  const std::wstring stage = L"server已退出 退出码=" + std::to_wstring(code);
  xiaotu::shell::boot_log(stage.c_str());
  if (g_app.navigated) return;

  KillTimer(hwnd, kTimerStartup);
  report_handoff_failure(L"服务端未能启动");
  const std::wstring text =
      L"服务端未能启动（退出码 " + std::to_wstring(code) +
      L"），没有给出访问地址。\n\n"
      L"常见原因：数据目录不可写、数据库被其他实例占用、"
      L"配置文件有误。\n\n最后输出：\n" +
      output_tail();
  show_error(text);
  DestroyWindow(hwnd);
}

void handle_timer(HWND hwnd, WPARAM wparam) {
  if (wparam == kTimerStartup && !g_app.navigated) {
    KillTimer(hwnd, kTimerStartup);
    xiaotu::shell::boot_log(L"启动超时");
    report_handoff_failure(L"等待服务端启动超时");
    show_error(L"等待服务端启动超时（" + std::to_wstring(g_startup_timeout_ms / 1000) +
               L" 秒）。\n\n可用 --startup-timeout <秒> 或环境变量 "
               L"XIAOTU_SHELL_STARTUP_TIMEOUT 调整等待上限。\n\n最后输出：\n" +
               output_tail());
    DestroyWindow(hwnd);
  } else if (wparam == kTimerUiHeartbeat) {
    // 诊断用：native_io 大文件 IO 期间该计时器应持续触发。
    static unsigned long long heartbeat_seq = 0;
    xiaotu::shell::boot_log(
        (L"UI心跳 seq=" + std::to_wstring(++heartbeat_seq)).c_str());
  }
}

void handle_update_event(LPARAM lparam) {
  // 更新桥的结果统一在这里落地：此刻在 UI 线程，可以安全操作 WebView2。
  std::unique_ptr<UpdateEventPayload> payload(
      reinterpret_cast<UpdateEventPayload*>(lparam));
  if (!payload) return;
  nlohmann::json message;
  message["event"] = payload->event;
  message["code"] = payload->code;
  message["detail"] = payload->detail;
  try {
    message["status"] = nlohmann::json::parse(payload->status_json);
  } catch (const nlohmann::json::exception&) {
    message["status"] = nlohmann::json::object();
  }
  // detail/status 万一含非法 UTF-8，dump 不能抛到窗口过程里。
  post_web_message_json(
      message.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
}

void handle_native_io_result(LPARAM lparam) {
  // 工作线程只 PostMessage；WebView2 调用在这里统一落到 UI 线程。
  std::unique_ptr<NativeIoResultPayload> payload(
      reinterpret_cast<NativeIoResultPayload*>(lparam));
  if (!payload) return;
  std::lock_guard<std::mutex> lock(g_webview_mutex);
  if (g_webview_for_post) {
    g_webview_for_post->PostWebMessageAsJson(payload->json.c_str());
  }
}

void destroy_window(HWND hwnd) {
  xiaotu::shell::save_window_state(hwnd);
  shutdown_child();
  g_shell_hwnd = nullptr;
  // 在途请求全部作废；工作线程完成时 finish() 返回空，不会往已销毁的窗口推结果。
  native_io_registry().clear();
  // 先清 post 指针：updater_win 后台回调还在跑，清 null 就不会往已释放的 webview 推消息。
  {
    std::lock_guard<std::mutex> lock(g_webview_mutex);
    g_webview_for_post = nullptr;
  }
  if (g_app.webview) {
    g_app.webview->Release();
    g_app.webview = nullptr;
  }
  if (g_app.controller) {
    g_app.controller->Close();
    g_app.controller->Release();
    g_app.controller = nullptr;
  }
  if (g_app.env) {
    g_app.env->Release();
    g_app.env = nullptr;
  }
  PostQuitMessage(0);
}

}  // namespace

LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  switch (msg) {
    case WM_SIZE:
      resize_webview();
      return 0;
    case kMsgServerUrl:
      handle_server_url(hwnd, lparam);
      return 0;
    case kMsgServerExited:
      handle_server_exited(hwnd);
      return 0;
    case kMsgUpdateGuide:
      xiaotu::shell::prompt_manual_install_if_needed(hwnd, wparam != 0);
      return 0;
    case WM_TIMER:
      handle_timer(hwnd, wparam);
      return 0;
    case kMsgUpdateEvent:
      handle_update_event(lparam);
      return 0;
    case kMsgNativeIoResult:
      handle_native_io_result(lparam);
      return 0;
    case WM_CLOSE:
      DestroyWindow(hwnd);
      return 0;
    case WM_DESTROY:
      destroy_window(hwnd);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd, msg, wparam, lparam);
}

}  // namespace xiaotu::win
