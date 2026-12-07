#include "shell_win_internal.h"

#include <shellapi.h>

#include <memory>

#include "shell_log.h"
#include "shell_relayup.h"
#include "win_encoding/encoding.h"
#include "xiaotu/update.h"

namespace xiaotu::win {

AppState g_app;
ICoreWebView2* g_webview_for_post = nullptr;
std::mutex g_webview_mutex;
std::atomic<HWND> g_shell_hwnd{nullptr};
UINT g_startup_timeout_ms = kDefaultStartupTimeoutMs;
HANDLE g_instance_mutex = nullptr;

std::wstring utf8_to_wide(const std::string& text) {
  return win_encoding::utf8_to_wide(text);
}

std::string wide_to_utf8(const std::wstring& text) {
  return win_encoding::wide_to_utf8(text);
}

std::wstring decode_output(const std::string& bytes) {
  return win_encoding::utf8_to_wide(win_encoding::decode_strict_utf8_or_acp(bytes));
}

void show_error(const std::wstring& text, UINT icon) {
  MessageBoxW(g_app.hwnd, text.c_str(), kWindowTitle, MB_OK | icon);
}

std::wstring output_tail(size_t limit) {
  std::lock_guard<std::mutex> lock(g_app.output_mutex);
  if (g_app.output_bytes.size() <= limit) return decode_output(g_app.output_bytes);
  return decode_output(g_app.output_bytes.substr(g_app.output_bytes.size() - limit));
}

std::wstring hresult_hex(HRESULT hr) {
  wchar_t buf[16];
  swprintf_s(buf, L"%08X", static_cast<unsigned>(hr));
  return buf;
}

void post_web_message_json(const std::string& json) {
  std::lock_guard<std::mutex> lock(g_webview_mutex);
  if (!g_webview_for_post) return;
  const std::wstring wide = utf8_to_wide(json);
  g_webview_for_post->PostWebMessageAsJson(wide.c_str());
}

xiaotu::updater::Completion BindCompletion(const std::string& event) {
  return [event](const std::string& code, const std::string& detail) {
    auto* payload = new UpdateEventPayload{
        event, code, detail, xiaotu::updater::UpdaterWin::instance().statusJson()};
    if (!g_shell_hwnd ||
        !PostMessageW(g_shell_hwnd, kMsgUpdateEvent, 0,
                      reinterpret_cast<LPARAM>(payload))) {
      delete payload;  // 窗口已销毁：丢弃事件，绝不在后台线程碰 WebView2
    }
  };
}

void report_handoff_failure(const wchar_t* reason) {
  if (!xiaotu::shell::shell_relayup_handoff_active()) return;
  xiaotu::shell::shell_relayup_report_failure(
      static_cast<int>(xiaotu::current_build_number()),
      wide_to_utf8(reason == nullptr ? L"" : reason));
}

void start_handoff_ready_watch() {
  if (!xiaotu::shell::shell_relayup_handoff_active()) return;
  const int build = static_cast<int>(xiaotu::current_build_number());
  xiaotu::shell::boot_log(L"更新交接：等待 server 与页面就绪后上报 ready");
  std::thread([build] {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(55);
    while (std::chrono::steady_clock::now() < deadline) {
      // 页面加载成功即证明 server 已正常响应（导航目标就是 server 的一次性地址）；
      // 不直接读 g_app.child，避免与 WM_DESTROY 的 shutdown_child 竞态。
      if (g_app.navigation_ok.load() && !g_app.stopping.load()) {
        std::string error;
        if (xiaotu::shell::shell_relayup_report_ready(build, error)) {
          xiaotu::shell::boot_log(L"更新交接：ready 已上报");
          return;
        }
        xiaotu::shell::boot_log(L"更新交接：ready 上报失败，继续等待 supervisor");
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    xiaotu::shell::boot_log(L"更新交接：就绪超时，上报 failure 并退出");
    xiaotu::shell::shell_relayup_report_failure(build, "shell 启动未能在时限内就绪");
    if (HWND hwnd = g_shell_hwnd.load()) PostMessageW(hwnd, WM_CLOSE, 0, 0);
  }).detach();
}

}  // namespace xiaotu::win
