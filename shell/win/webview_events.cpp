#include "shell_win_internal.h"

#include <WebView2EnvironmentOptions.h>
#include <wrl.h>

#include <objbase.h>

#include <cstring>
#include <iterator>
#include <string>
#include <utility>

#include "print_pdf.h"
#include "shell_log.h"
#include "shell_paths.h"

namespace xiaotu::win {
namespace {

std::string read_web_message(ICoreWebView2WebMessageReceivedEventArgs* args) {
  PWSTR raw = nullptr;
  // 前端既可能 postMessage(JSON 字符串)，也可能 postMessage(对象)。
  // TryGetWebMessageAsString 只对「字符串消息」成功；对象消息必须用 get_WebMessageAsJson，
  // 否则对象消息会被当成失败直接丢弃（PDF 导出点了没反应就是这么来的）。
  if (SUCCEEDED(args->TryGetWebMessageAsString(&raw)) && raw) {
    std::string message = wide_to_utf8(raw);
    CoTaskMemFree(raw);
    return message;
  }
  raw = nullptr;
  if (FAILED(args->get_WebMessageAsJson(&raw)) || !raw) return {};
  std::string message = wide_to_utf8(raw);
  CoTaskMemFree(raw);
  return message;
}

class WebMessageReceivedHandler final
    : public ICoreWebView2WebMessageReceivedEventHandler {
 public:
  explicit WebMessageReceivedHandler(ICoreWebView2* webview, ICoreWebView2Environment* env)
      : webview_(webview), env_(env) {
    webview_->AddRef();
    if (env_) env_->AddRef();
  }
  ~WebMessageReceivedHandler() {
    if (webview_) webview_->Release();
    if (env_) env_->Release();
  }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == __uuidof(ICoreWebView2WebMessageReceivedEventHandler)) {
      *ppv = static_cast<ICoreWebView2WebMessageReceivedEventHandler*>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override {
    return static_cast<ULONG>(InterlockedIncrement(&ref_));
  }
  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG count = static_cast<ULONG>(InterlockedDecrement(&ref_));
    if (count == 0) delete this;
    return count;
  }
  HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender,
                                   ICoreWebView2WebMessageReceivedEventArgs* args) override {
    (void)sender;
    const std::string message = read_web_message(args);
    if (message.empty()) return S_OK;
    try {
      const auto json = nlohmann::json::parse(message);
      if (json.value("kind", "") == "printPdf") handle_print_pdf(webview_, env_, json);
    } catch (...) {
      /* JSON 解析失败忽略 */
    }
    return S_OK;
  }

 private:
  LONG ref_ = 1;
  ICoreWebView2* webview_;
  ICoreWebView2Environment* env_ = nullptr;
};

class NavigationCompleted final : public ICoreWebView2NavigationCompletedEventHandler {
 public:
  explicit NavigationCompleted(AppState* app) : app_(app) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown ||
        riid == __uuidof(ICoreWebView2NavigationCompletedEventHandler)) {
      *ppv = static_cast<ICoreWebView2NavigationCompletedEventHandler*>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override {
    return static_cast<ULONG>(InterlockedIncrement(&ref_));
  }
  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG count = static_cast<ULONG>(InterlockedDecrement(&ref_));
    if (count == 0) delete this;
    return count;
  }
  HRESULT STDMETHODCALLTYPE Invoke(
      ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) override {
    BOOL success = FALSE;
    if (args != nullptr) args->get_IsSuccess(&success);
    app_->navigation_ok = success != FALSE;
    app_->navigation_completed = true;
    xiaotu::shell::boot_log(app_->navigation_ok.load() ? L"导航完成" : L"导航失败");
    return S_OK;
  }

 private:
  LONG ref_ = 1;
  AppState* app_;
};

void register_host_objects(ICoreWebView2* webview) {
  // AddHostObjectToScript 接收 IDispatch*（VARIANT 的 vt=VT_DISPATCH），
  // 失败时我们 Release 让它 refcount 归零自动 delete。
  VARIANT updater{};
  updater.vt = VT_DISPATCH;
  updater.pdispVal = create_updater_host();
  if (FAILED(webview->AddHostObjectToScript(L"updater_win", &updater))) {
    // AddHostObjectToScript 失败时不接管引用，手动 Release 回收。
    updater.pdispVal->Release();
  }

  VARIANT native_io{};
  native_io.vt = VT_DISPATCH;
  native_io.pdispVal = create_native_io_host();
  if (FAILED(webview->AddHostObjectToScript(L"native_io", &native_io))) {
    native_io.pdispVal->Release();
  }
}

class ControllerCompleted final
    : public ICoreWebView2CreateCoreWebView2ControllerCompletedHandler {
 public:
  explicit ControllerCompleted(AppState* app) : app_(app) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown ||
        riid == __uuidof(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler)) {
      *ppv = static_cast<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler*>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override {
    return static_cast<ULONG>(InterlockedIncrement(&ref_));
  }
  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG count = static_cast<ULONG>(InterlockedDecrement(&ref_));
    if (count == 0) delete this;
    return count;
  }
  HRESULT STDMETHODCALLTYPE Invoke(HRESULT result,
                                   ICoreWebView2Controller* controller) override {
    if (FAILED(result) || controller == nullptr) {
      show_error(L"创建 WebView2 视图失败（HRESULT 0x" + hresult_hex(result) +
                 L"）。\n\n请确认已安装 WebView2 Runtime。");
      return S_OK;
    }
    controller->AddRef();
    app_->controller = controller;
    if (FAILED(controller->get_CoreWebView2(&app_->webview)) || app_->webview == nullptr) {
      show_error(L"获取 WebView2 核心对象失败。");
      return S_OK;
    }
    app_->controller_ready = true;
    xiaotu::shell::boot_log(L"WebView2就绪");
    register_host_objects(app_->webview);
    // 注册 WebMessageReceived —— 前端用 chrome.webview.postMessage({...}) 发的消息。
    app_->webview->add_WebMessageReceived(
        new WebMessageReceivedHandler(app_->webview, app_->env), nullptr);
    // 导航结果用于 relayup 交接后的 ready 判定：页面真正加载成功才算壳可用。
    app_->webview->add_NavigationCompleted(new NavigationCompleted(app_), nullptr);
    // 给文件对话框用的主窗口句柄
    g_shell_hwnd = app_->hwnd;
    // 给 updater_win 异步回调用的 webview 指针
    {
      std::lock_guard<std::mutex> lock(g_webview_mutex);
      g_webview_for_post = app_->webview;
    }
    resize_webview();
    if (!app_->pending_url.empty()) navigate_when_ready(app_->pending_url);
    return S_OK;
  }

 private:
  LONG ref_ = 1;
  AppState* app_;
};

class EnvironmentCompleted final
    : public ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler {
 public:
  explicit EnvironmentCompleted(AppState* app) : app_(app) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown ||
        riid == __uuidof(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler)) {
      *ppv = static_cast<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override {
    return static_cast<ULONG>(InterlockedIncrement(&ref_));
  }
  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG count = static_cast<ULONG>(InterlockedDecrement(&ref_));
    if (count == 0) delete this;
    return count;
  }
  HRESULT STDMETHODCALLTYPE Invoke(HRESULT result, ICoreWebView2Environment* env) override {
    if (FAILED(result) || env == nullptr) {
      show_error(L"初始化 WebView2 失败（HRESULT 0x" + hresult_hex(result) +
                 L"）。\n\n本机需要 WebView2 Runtime：\n"
                 L"https://go.microsoft.com/fwlink/p/?LinkId=2124703\n"
                 L"安装后重新启动本程序。");
      return S_OK;
    }
    env->AddRef();
    app_->env = env;
    const HRESULT hr =
        env->CreateCoreWebView2Controller(app_->hwnd, new ControllerCompleted(app_));
    if (FAILED(hr)) {
      show_error(L"创建 WebView2 控制器失败（HRESULT 0x" + hresult_hex(hr) + L"）。");
    }
    return S_OK;
  }

 private:
  LONG ref_ = 1;
  AppState* app_;
};

}  // namespace

void resize_webview() {
  if (!g_app.controller_ready || !g_app.controller) return;
  RECT rc{};
  GetClientRect(g_app.hwnd, &rc);
  g_app.controller->put_Bounds(rc);
}

void navigate_when_ready(const std::wstring& url) {
  g_app.pending_url = url;
  if (!g_app.controller_ready || !g_app.webview || g_app.navigated) return;
  g_app.navigated = true;
  xiaotu::shell::boot_log(L"导航开始");
  g_app.webview->Navigate(url.c_str());
}

bool init_webview() {
  std::wstring user_data = xiaotu::shell::app_data_dir() + L"\\webview2";
  xiaotu::shell::ensure_directory(user_data);
  // 诊断/自动化用：允许通过环境变量追加 WebView2 浏览器参数（如 --remote-debugging-port），
  // 默认不设置时行为与之前完全一致。
  Microsoft::WRL::ComPtr<CoreWebView2EnvironmentOptions> options;
  wchar_t extra_args[1024] = {};
  const DWORD extra_len = GetEnvironmentVariableW(
      L"XIAOTU_SHELL_WEBVIEW2_ARGS", extra_args, static_cast<DWORD>(std::size(extra_args)));
  if (extra_len > 0 && extra_len < std::size(extra_args)) {
    options = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
    options->put_AdditionalBrowserArguments(extra_args);
  }
  const HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
      nullptr, user_data.c_str(), options.Get(), new EnvironmentCompleted(&g_app));
  if (FAILED(hr)) {
    show_error(L"无法创建 WebView2 环境（HRESULT 0x" + hresult_hex(hr) +
               L"）。\n\n本机需要 WebView2 Runtime：\n"
               L"https://go.microsoft.com/fwlink/p/?LinkId=2124703");
    return false;
  }
  return true;
}

}  // namespace xiaotu::win
