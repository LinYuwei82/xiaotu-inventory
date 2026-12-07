#pragma once

// main.cpp 及其职责实现单元的内部共享契约；不供 shell/win 之外使用。

#include <windows.h>

// WIN32_LEAN_AND_MEAN 下必须先引入 objbase.h，WebView2.h 依赖其中的 COM 声明。
#include <objbase.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include <WebView2.h>

#include "native_io_ipc.h"
#include "nlohmann/json.hpp"
#include "updater_win.h"

namespace xiaotu::win {

inline constexpr wchar_t kWindowClass[] = L"XiaotuShellWindow";
inline constexpr wchar_t kWindowTitle[] = L"小兔进销存";
inline constexpr UINT kMsgServerUrl = WM_APP + 1;
inline constexpr UINT kMsgServerExited = WM_APP + 2;
inline constexpr UINT kMsgUpdateEvent = WM_APP + 3;
inline constexpr UINT kMsgUpdateGuide = WM_APP + 9;
inline constexpr UINT kMsgNativeIoResult = WM_APP + 10;
inline constexpr UINT_PTR kTimerStartup = 1;
inline constexpr UINT_PTR kTimerUiHeartbeat = 2;
inline constexpr UINT kDefaultStartupTimeoutMs = 30000;
inline constexpr UINT kMinStartupTimeoutMs = 1000;
inline constexpr UINT kMaxStartupTimeoutMs = 600000;
inline constexpr int kDefaultWidth = 1280;
inline constexpr int kDefaultHeight = 840;
inline constexpr wchar_t kInstanceMutexName[] =
    L"Local\\xiaotu-shell-single-instance";

struct AppState {
  HWND hwnd = nullptr;
  HANDLE job = nullptr;            // 关句柄即杀子进程，避免孤儿
  HANDLE child = nullptr;          // 子进程句柄
  HANDLE stdout_read = nullptr;    // 子进程 stdout/stderr 读端
  std::thread reader;

  ICoreWebView2Environment* env = nullptr;
  ICoreWebView2Controller* controller = nullptr;
  ICoreWebView2* webview = nullptr;

  std::wstring pending_url;
  bool controller_ready = false;
  bool navigated = false;
  // relayup 交接后的新壳必须等页面真正加载成功后再 report_update_ready。
  std::atomic<bool> navigation_ok{false};
  std::atomic<bool> navigation_completed{false};
  std::atomic<bool> stopping{false};

  std::mutex output_mutex;
  std::string output_bytes;        // 子进程输出（原始字节，用于排错）
};

extern AppState g_app;
extern ICoreWebView2* g_webview_for_post;
extern std::mutex g_webview_mutex;
extern std::atomic<HWND> g_shell_hwnd;
extern UINT g_startup_timeout_ms;
extern HANDLE g_instance_mutex;

std::wstring utf8_to_wide(const std::string& text);
std::string wide_to_utf8(const std::wstring& text);
std::wstring decode_output(const std::string& bytes);
void show_error(const std::wstring& text, UINT icon = MB_ICONERROR);
std::wstring output_tail(size_t limit = 1200);
std::wstring hresult_hex(HRESULT hr);

void post_web_message_json(const std::string& json);

struct UpdateEventPayload {
  std::string event;
  std::string code;
  std::string detail;
  std::string status_json;  // 在后台线程取的快照，避免主线程再读一次状态
};

struct NativeIoResultPayload {
  std::wstring json;
};

xiaotu::updater::Completion BindCompletion(const std::string& event);
void report_handoff_failure(const wchar_t* reason);
void start_handoff_ready_watch();

// COM IDispatch 共用支持。
class BoundMethod final : public IDispatch {
 public:
  BoundMethod(IDispatch* target, DISPID dispid);
  ~BoundMethod();

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override;
  ULONG STDMETHODCALLTYPE AddRef() override;
  ULONG STDMETHODCALLTYPE Release() override;
  HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT* count) override;
  HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT, LCID, ITypeInfo**) override;
  HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID, LPOLESTR* names, UINT count, LCID,
                                          DISPID* ids) override;
  HRESULT STDMETHODCALLTYPE Invoke(DISPID, REFIID, LCID, WORD, DISPPARAMS*, VARIANT*,
                                   EXCEPINFO*, UINT*) override;

 private:
  LONG ref_ = 1;
  IDispatch* target_;
  DISPID dispid_;
};

HRESULT make_bound_method(IDispatch* target, DISPID dispid, VARIANT* result);
HRESULT set_variant_string(VARIANT* result, const std::string& text);
HRESULT set_variant_bool(VARIANT* result, bool value);
IDispatch* create_updater_host();
IDispatch* create_native_io_host();

// native_io 注册表、任务队列与 UI 回送。
xiaotu::host::NativeIoRequestRegistry& native_io_registry();
xiaotu::host::SerialTaskRunner& native_io_runner();
void post_native_io_json(const std::string& json);
void finish_native_io(const std::shared_ptr<xiaotu::host::NativeIoRequest>& request,
                      const char* status, const char* code, const std::string& message = {},
                      nlohmann::json payload = nlohmann::json::object(), double queue_ms = 0,
                      double io_ms = 0);
void finish_native_io_error(const std::shared_ptr<xiaotu::host::NativeIoRequest>& request,
                            const char* code, const std::string& message);
void finish_native_io_cancel(
    const std::shared_ptr<xiaotu::host::NativeIoRequest>& request);

// server 子进程与输出握手。
bool launch_server(std::wstring* error);
void start_reader();
void shutdown_child();

// WebView2 与窗口。
void resize_webview();
void navigate_when_ready(const std::wstring& url);
bool init_webview();
LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

}  // namespace xiaotu::win
