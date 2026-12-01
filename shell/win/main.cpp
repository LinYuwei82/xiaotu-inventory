// 小兔进销存 Windows 桌面壳
//
// 职责：拉起同目录的 xiaotu-server.exe（单机形态），从它的输出里取一次性访问地址，
// 用 WebView2 显示。关窗时终止子进程，不留孤儿。
//
// 握手优先用服务端写的单行 ASCII JSON（"XIAOTU_ENDPOINT "，见 shell/common/endpoint.h），
// 按 pid 确认是本次拉起的实例；旧版服务端没有该行时回退到 "http://.../#t=" 标记。
// 两条路径都不依赖中文，因此服务端以 UTF-8 或 GBK 输出都能正确识别；
// 只有给用户看错误信息时才做编码嗅探。

#include <windows.h>

// WIN32_LEAN_AND_MEAN 下 windows.h 不带 basetyps.h，而 WebView2.h 用到其中的
// interface 宏与 COM 声明，必须显式包含。
#include <objbase.h>
// CommandLineToArgvW
#include <shellapi.h>
#include <cstdlib>
// IFileDialog / IFileSaveDialog / IFileOpenDialog —— 文件对话框（不在 WIN32_LEAN_AND_MEAN 默认包含里）
#include <shobjidl.h>
// CreateDispTypeInfo：给 WebView2 HostObject 提供 ITypeInfo（区分方法与属性）
#include <oleauto.h>
// DISP_E_TOOFEWPARAMS 不在 WIN32_LEAN_AND_MEAN 包含的头里，直接用 E_INVALIDARG 表达参数不足。
// OAIdl.h / dispids.h 都会引入大量 oidl 常量，没必要为一个错误码 include 进来。

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <functional>
#include <iterator>

#include <wrl.h>

#include "WebView2.h"
#include "WebView2EnvironmentOptions.h"
#include "endpoint.h"
#include "host_contract.h"
#include "native_io_ipc.h"
#include "shell_log.h"
#include "shell_paths.h"
#include "shell_relayup.h"
#include "update_guard.h"
#include "updater_win.h"
#include "window_state.h"
#include "win_encoding/encoding.h"
#include "xiaotu/log.h"
#include "xiaotu/update.h"
#include "nlohmann/json.hpp"

// OpenSSL base64 编解码 —— shell 已链接 OpenSSL::SSL OpenSSL::Crypto
#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/buffer.h>

namespace {

// 路径、启动日志、窗口记忆是纯平台逻辑，已拆到独立编译单元（见各自的 .h）。
using xiaotu::shell::app_data_dir;
using xiaotu::shell::boot_log;
using xiaotu::shell::ensure_directory;
using xiaotu::shell::exe_directory;
using xiaotu::shell::load_window_state;
using xiaotu::shell::save_window_state;
using xiaotu::shell::WindowState;

constexpr wchar_t kWindowClass[] = L"XiaotuShellWindow";
constexpr wchar_t kWindowTitle[] = L"小兔进销存";
constexpr UINT kMsgServerUrl = WM_APP + 1;
constexpr UINT kMsgServerExited = WM_APP + 2;
constexpr UINT kMsgUpdateEvent = WM_APP + 3;
constexpr UINT kMsgUpdateGuide = WM_APP + 9;
constexpr UINT kMsgNativeIoResult = WM_APP + 10;
constexpr UINT_PTR kTimerStartup = 1;
constexpr UINT_PTR kTimerUiHeartbeat = 2;
constexpr UINT kDefaultStartupTimeoutMs = 30000;
constexpr UINT kMinStartupTimeoutMs = 1000;
constexpr UINT kMaxStartupTimeoutMs = 600000;
constexpr int kDefaultWidth = 1280;
constexpr int kDefaultHeight = 840;

// 单实例：Local\ 前缀表示"当前登录会话"，同一台机器上不同用户（含 RDP 会话）
// 各有自己的实例，不会互相挤掉；不要换成 Global\。
constexpr wchar_t kInstanceMutexName[] = L"Local\\xiaotu-shell-single-instance";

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
  // WebView2 NavigationCompleted 的最终结果（success）与是否已完成。
  // relayup 交接后的新壳必须等页面真正加载成功后再 report_update_ready。
  std::atomic<bool> navigation_ok{false};
  std::atomic<bool> navigation_completed{false};
  std::atomic<bool> stopping{false};

  std::mutex output_mutex;
  std::string output_bytes;        // 子进程输出（原始字节，用于排错）
};

AppState g_app;

// ---------- WebView2 ↔ 前端消息桥 ----------
//
// 设计：
//   C++ 端（updater_win）在后台线程跑清单检查/下载/安装，完成后用
//   g_webview->PostWebMessageAsJson("{event: "checkNow", code: "...", status: {...}}")
//   推给前端。前端统一监听 window.chrome.webview.addEventListener('message', ...)
//
//   JS 桥本身（UpdaterHost）只暴露同步/触发型方法——返回当前状态或立即触发后台动作，
//   真正的异步结果走 PostWebMessage 推回去。避免在 IDispatch::Invoke 里阻塞 UI 线程。

// 当前 webview 指针（ControllerCompleted 里设置，WM_DESTROY 里清 null），
// 供 updater_win 的异步回调把结果推回前端。
ICoreWebView2* g_webview_for_post = nullptr;
std::mutex g_webview_mutex;

// 主窗口句柄：文件对话框 + 安装 STARTED 后优雅自退。
// 更新回调来自后台线程，也会读它决定往哪里 PostMessage，所以用原子量。
std::atomic<HWND> g_shell_hwnd{nullptr};

// relayup 交接失败的统一上报：非交接环境直接 no-op。
void report_handoff_failure(const wchar_t* reason) {
  if (!xiaotu::shell::shell_relayup_handoff_active()) return;
  xiaotu::shell::shell_relayup_report_failure(
      static_cast<int>(xiaotu::current_build_number()),
      win_encoding::wide_to_utf8(reason == nullptr ? L"" : reason));
}

// 交接后的新壳：等 server 还活着且 WebView2 页面加载成功，再向 supervisor 报 ready。
// ready 的 ack 到达前 relayup 不会 commit；超时则报 failure 并退出，由 relayup 回滚壳二进制。
// 时长留 55s，小于壳默认的 60s health_timeout，保证失败时是壳主动上报而不是被动超时。
void start_handoff_ready_watch() {
  if (!xiaotu::shell::shell_relayup_handoff_active()) return;
  const int build = static_cast<int>(xiaotu::current_build_number());
  boot_log(L"更新交接：等待 server 与页面就绪后上报 ready");
  std::thread([build] {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(55);
    while (std::chrono::steady_clock::now() < deadline) {
      // 页面加载成功即证明 server 已正常响应（导航目标就是 server 的一次性地址）；
      // 不直接读 g_app.child，避免与 WM_DESTROY 的 shutdown_child 竞态。
      if (g_app.navigation_ok.load() && !g_app.stopping.load()) {
        std::string error;
        if (xiaotu::shell::shell_relayup_report_ready(build, error)) {
          boot_log(L"更新交接：ready 已上报");
          return;
        }
        boot_log(L"更新交接：ready 上报失败，继续等待 supervisor");
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    boot_log(L"更新交接：就绪超时，上报 failure 并退出");
    xiaotu::shell::shell_relayup_report_failure(build, "shell 启动未能在时限内就绪");
    if (HWND hwnd = g_shell_hwnd.load()) PostMessageW(hwnd, WM_CLOSE, 0, 0);
  }).detach();
}

// UTF-8 → UTF-16。不能用 std::wstring(json.begin(), json.end())：
// 那样是把每个字节当成一个 wchar_t，中文会变成乱码（PostWebMessageAsJson 按 UTF-16 解析）。
static std::wstring utf8_to_wide(const std::string& s) {
  return win_encoding::utf8_to_wide(s);
}

static void post_web_message_json(const std::string& json) {
  std::lock_guard<std::mutex> lock(g_webview_mutex);
  if (!g_webview_for_post) return;
  std::wstring wide = utf8_to_wide(json);
  g_webview_for_post->PostWebMessageAsJson(wide.c_str());
}

// 把 updater_win 的 Completion 回调接到主线程 → PostWebMessage 推给前端。
//
// 契约：Completion 可能在引擎/下载/安装任意后台线程触发，而 WebView2 是 STA 对象，
// 只允许在创建它的 UI 线程上调用。所以这里只做「装进堆对象 + PostMessage」，
// 由窗口过程真正读 statusJson 并 PostWebMessageAsJson（见 kMsgUpdateEvent）。
struct UpdateEventPayload {
  std::string event;
  std::string code;
  std::string detail;
  std::string status_json;  // 在后台线程取的快照，避免主线程再读一次状态
};

static xiaotu::updater::Completion BindCompletion(const std::string& event) {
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

// UpdaterHost —— 最小 IDispatch 实现，暴露给前端做 WebView2 HostObject。
//
// 方法 DISPID 映射：
//   1 checkNow()            立即触发清单检查（立即返回空；结果走 PostWebMessage）
//   2 downloadUpdate()     触发后台下载 setup.exe
//   3 installUpdate()      触发 ISCC 静默覆盖
//   4 cancelPrefetch()     取消下载
//   5 setOptions(auto_check, prefetch) 设置后台检查开关
//   6 statusJson()         返回当前状态 JSON（同步）
//   7 checkMinSupportedVersion() 检查服务端最低要求
//   8 installResult()      协助器安装结果 JSON（同步，重启后拉一次）
//   9 ackInstallResult()   删除结果文件（一次性展示）
//  10 reportStartup()      前端启动时触发，把状态/安装结果用 WebMessage 推回去

// WebView2 用 ITypeInfo 区分成员的种类（方法/属性）。GetTypeInfoCount 返回 0 时，
// 运行时把成员访问一律当成属性读取（Invoke 收到 DISPATCH_PROPERTYGET），JS 里再
// obj.method() 就会报 "Unable to call method on non-function."。用
// CreateDispTypeInfo 按下面的静态描述表生成最小类型信息即可。参数统一声明为
// VT_VARIANT：脚本侧传什么类型由 Invoke 自己解析。
PARAMDATA kTwoVariantParams[] = {
    {const_cast<OLECHAR*>(L"arg0"), VT_VARIANT},
    {const_cast<OLECHAR*>(L"arg1"), VT_VARIANT},
};
METHODDATA kUpdaterMethods[] = {
    {const_cast<OLECHAR*>(L"checkNow"), nullptr, 1, 0, CC_STDCALL, 0, DISPATCH_METHOD, VT_VARIANT},
    {const_cast<OLECHAR*>(L"downloadUpdate"), nullptr, 2, 1, CC_STDCALL, 0, DISPATCH_METHOD, VT_VARIANT},
    {const_cast<OLECHAR*>(L"installUpdate"), nullptr, 3, 2, CC_STDCALL, 0, DISPATCH_METHOD, VT_VARIANT},
    {const_cast<OLECHAR*>(L"cancelPrefetch"), nullptr, 4, 3, CC_STDCALL, 0, DISPATCH_METHOD, VT_VARIANT},
    {const_cast<OLECHAR*>(L"setOptions"), kTwoVariantParams, 5, 4, CC_STDCALL, 2, DISPATCH_METHOD, VT_VARIANT},
    {const_cast<OLECHAR*>(L"statusJson"), nullptr, 6, 5, CC_STDCALL, 0, DISPATCH_METHOD, VT_VARIANT},
    {const_cast<OLECHAR*>(L"checkMinSupportedVersion"), nullptr, 7, 6, CC_STDCALL, 0, DISPATCH_METHOD, VT_VARIANT},
    {const_cast<OLECHAR*>(L"installResult"), nullptr, 8, 7, CC_STDCALL, 0, DISPATCH_METHOD, VT_VARIANT},
    {const_cast<OLECHAR*>(L"ackInstallResult"), nullptr, 9, 8, CC_STDCALL, 0, DISPATCH_METHOD, VT_VARIANT},
    {const_cast<OLECHAR*>(L"reportStartup"), nullptr, 10, 9, CC_STDCALL, 0, DISPATCH_METHOD, VT_VARIANT},
};
INTERFACEDATA kUpdaterInterface = {kUpdaterMethods, 10};

// 静态局部变量的初始化是线程安全的；失败时返回 nullptr，调用方退回旧行为。
ITypeInfo* updater_type_info() {
  static ITypeInfo* ti = []() -> ITypeInfo* {
    ITypeInfo* created = nullptr;
    if (FAILED(CreateDispTypeInfo(&kUpdaterInterface, LOCALE_USER_DEFAULT, &created))) {
      return nullptr;
    }
    return created;
  }();
  return ti;
}

// WebView2 读取成员（get 请求）时，方法必须返回一个「可调用的分派对象」；
// 返回字符串/布尔等普通值会被当成属性值，JS 里再调用就报
// "Unable to call method on non-function."。BoundMethod 把 apply 请求
// （空方法名 + DISPATCH_METHOD）转发回宿主对象的具体 DISPID。
class BoundMethod : public IDispatch {
 public:
  BoundMethod(IDispatch* target, DISPID dispid) : target_(target), dispid_(dispid) {
    target_->AddRef();
  }
  ~BoundMethod() { target_->Release(); }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IDispatch) {
      *ppv = static_cast<IDispatch*>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&ref_)); }
  ULONG STDMETHODCALLTYPE Release() override {
    ULONG c = static_cast<ULONG>(InterlockedDecrement(&ref_));
    if (c == 0) delete this;
    return c;
  }
  HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT* ctinfo) override {
    if (!ctinfo) return E_POINTER;
    *ctinfo = 0;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT, LCID, ITypeInfo**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID, LPOLESTR* names, UINT count, LCID, DISPID* ids) override {
    // 运行时对函数对象用空名字解析，直接映射到默认成员。
    if (!count || !names || !ids) return S_OK;
    if (names[0] && names[0][0] == L'\0') { ids[0] = DISPID_VALUE; return S_OK; }
    return DISP_E_UNKNOWNNAME;
  }
  HRESULT STDMETHODCALLTYPE Invoke(DISPID, REFIID riid, LCID lcid, WORD flags,
                                   DISPPARAMS* params, VARIANT* result,
                                   EXCEPINFO* excep, UINT* arg_err) override {
    return target_->Invoke(dispid_, riid, lcid, flags, params, result, excep, arg_err);
  }

 private:
  LONG ref_ = 1;
  IDispatch* target_;
  DISPID dispid_;
};

static HRESULT make_bound_method(IDispatch* target, DISPID dispid, VARIANT* result) {
  if (!result) return S_OK;
  result->vt = VT_DISPATCH;
  result->pdispVal = new BoundMethod(target, dispid);
  return S_OK;
}

class UpdaterHost : public IDispatch {
 public:
  UpdaterHost() : ref_(1) {}
  ~UpdaterHost() = default;

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IDispatch) {
      *ppv = static_cast<IDispatch*>(this);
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
    ULONG c = static_cast<ULONG>(InterlockedDecrement(&ref_));
    if (c == 0) delete this;
    return c;
  }
  HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT* ctinfo) override {
    if (!ctinfo) return E_POINTER;
    // 必须报告有类型信息：WebView2 靠它判断成员是方法还是属性。
    *ctinfo = updater_type_info() ? 1 : 0;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT index, LCID, ITypeInfo** pp) override {
    if (!pp) return E_POINTER;
    if (index != 0) return DISP_E_BADINDEX;
    ITypeInfo* ti = updater_type_info();
    if (!ti) return E_NOTIMPL;
    ti->AddRef();
    *pp = ti;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID, LPOLESTR* names, UINT count, LCID, DISPID* ids) override {
    static const wchar_t* kNames[] = {
        L"checkNow", L"downloadUpdate", L"installUpdate",
        L"cancelPrefetch", L"setOptions", L"statusJson",
        L"checkMinSupportedVersion", L"installResult",
        L"ackInstallResult", L"reportStartup",
    };
    for (UINT i = 0; i < count; ++i) {
      ids[i] = DISPID_UNKNOWN;
      for (UINT j = 0; j < 10; ++j) {
        if (wcscmp(names[i], kNames[j]) == 0) { ids[i] = static_cast<DISPID>(j + 1); break; }
      }
      if (ids[i] == DISPID_UNKNOWN) return DISP_E_UNKNOWNNAME;
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE Invoke(DISPID dispid, REFIID, LCID, WORD flags,
                                   DISPPARAMS* params, VARIANT* result,
                                   EXCEPINFO*, UINT*) override {
    // 属性读取：运行时用 get 探测成员，返回绑定方法对象，JS 才能 obj.method(...)
    if ((flags & DISPATCH_PROPERTYGET) && !(flags & (DISPATCH_METHOD | DISPATCH_PROPERTYPUT))) {
      if (dispid >= 1 && dispid <= 10) return make_bound_method(this, dispid, result);
      return DISP_E_MEMBERNOTFOUND;
    }
    auto& upd = xiaotu::updater::UpdaterWin::instance();
    auto set_str = [&](const std::string& s) -> HRESULT {
      if (!result) return S_OK;
      // BSTR 是 UTF-16：直接塞 UTF-8 字节会把中文变乱码，必须先转换。
      const std::wstring wide = utf8_to_wide(s);
      result->vt = VT_BSTR;
      result->bstrVal = SysAllocString(wide.c_str());
      return result->bstrVal ? S_OK : E_OUTOFMEMORY;
    };
    switch (dispid) {
      case 1: upd.checkNow(BindCompletion("checkNow")); return set_str("");
      case 2: upd.downloadUpdate(BindCompletion("downloadUpdate")); return set_str("");
      case 3: {
        auto base = BindCompletion("installUpdate");
        upd.installUpdate([base](const std::string& code, const std::string& detail) {
          base(code, detail);
          // mote 模式：STARTED=setup 已启动（Inno /RELAUNCH=1 负责替换与重启），
          // 壳必须退出，否则运行中的 exe 被占用，覆盖不了。WM_CLOSE → shutdown_child
          // 经 Job Object 带走 server 进程树。
          // MANUAL=绿色版只打开了 zip 目录：这里不能再关窗，否则用户什么都还没看到
          // 就「闪退」了；留在界面上按提示手动关闭并解压覆盖。
          if (code == xiaotu::host::kCodeStarted && g_shell_hwnd) {
            // relayup 在替换后自己拉起新壳；若它拉不起来（例如非 ASCII
            // 安装路径），窗口会消失且无人重启。这里额外拉一个独立看门狗，
            // 超时仍没有壳进程时用本机 exe 重新打开并提示手动安装。
            std::wstring watchdog_error;
            if (!xiaotu::shell::start_update_watchdog(GetCurrentProcessId(), &watchdog_error)) {
              xiaotu::log_warn("更新看门狗：启动失败 " +
                               win_encoding::wide_to_utf8(watchdog_error));
            }
            PostMessageW(g_shell_hwnd, WM_CLOSE, 0, 0);
          }
        });
        return set_str("");
      }
      case 4: upd.cancelPrefetch(BindCompletion("cancelPrefetch")); return set_str("");
      case 5: {
        if (!params || params->cArgs < 2) return E_INVALIDARG;
        bool ac = (params->rgvarg[params->cArgs - 2].vt == VT_BOOL) &&
                  (params->rgvarg[params->cArgs - 2].boolVal != VARIANT_FALSE);
        bool pf = (params->rgvarg[params->cArgs - 1].vt == VT_BOOL) &&
                  (params->rgvarg[params->cArgs - 1].boolVal != VARIANT_FALSE);
        upd.setOptions(ac, pf, BindCompletion("setOptions"));
        return set_str("");
      }
      case 6: return set_str(upd.statusJson());
      case 7: upd.checkMinSupportedVersion(BindCompletion("checkMinSupportedVersion")); return set_str("");
      case 8: return set_str(upd.installResultJson());
      case 9: upd.ackInstallResult(); return set_str("");
      case 10: {
        // 前端启动/刷新时触发（void 方法）：用事件推送状态与安装结果，
        // 不依赖 HostObject 返回值（部分环境下返回值调用拿不到结果）。
        nlohmann::json j;
        j["event"] = "startup";
        try {
          j["status"] = nlohmann::json::parse(upd.statusJson());
        } catch (const nlohmann::json::exception&) {
          j["status"] = nlohmann::json::object();
        }
        try {
          j["install_result"] = nlohmann::json::parse(upd.installResultJson());
        } catch (const nlohmann::json::exception&) {
        }
        post_web_message_json(
            j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
        return set_str("");
      }
      default: return DISP_E_MEMBERNOTFOUND;
    }
  }

 private:
  LONG ref_ = 1;
};

// ---------- Native IO Host（文件对话框 + base64） ----------

std::wstring u8_to_w(const std::string& s) {
  return win_encoding::utf8_to_wide(s);
}

std::string w_to_u8(const std::wstring& s) {
  return win_encoding::wide_to_utf8(s);
}

// base64 文本校验：前端只发标准字母表，不做宽松容错，避免把损坏内容写成文件。
bool is_base64_text(const std::string& text) {
  if (text.empty()) return true;
  if (text.size() % 4 != 0) return false;
  size_t padding = 0;
  for (size_t i = 0; i < text.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    const bool alphabet = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                          (c >= '0' && c <= '9') || c == '+' || c == '/';
    if (c == '=') {
      ++padding;
      if (padding > 2) return false;
      continue;
    }
    if (!alphabet || padding > 0) return false;
  }
  return true;
}

// OpenSSL base64 解码（无换行）。ok=false 表示输入非法或解码失败。
std::vector<uint8_t> base64_decode(const std::string& b64, bool* ok) {
  if (ok) *ok = false;
  if (b64.empty()) {
    if (ok) *ok = true;
    return {};
  }
  if (!is_base64_text(b64)) return {};
  std::vector<uint8_t> out((b64.size() / 4) * 3);
  const int decoded = EVP_DecodeBlock(
      out.data(), reinterpret_cast<const unsigned char*>(b64.data()), static_cast<int>(b64.size()));
  if (decoded < 0) return {};
  size_t padding = 0;
  while (padding < 2 && b64.size() > padding && b64[b64.size() - 1 - padding] == '=') ++padding;
  if (static_cast<size_t>(decoded) < padding) return {};
  out.resize(static_cast<size_t>(decoded) - padding);
  if (ok) *ok = true;
  return out;
}

// OpenSSL base64 编码（无换行）
std::string base64_encode(const uint8_t* data, size_t len) {
  if (!data || len == 0) return "";
  BIO* b64_bio = BIO_new(BIO_f_base64());
  BIO* mem = BIO_new(BIO_s_mem());
  if (!b64_bio || !mem) { BIO_free(b64_bio); BIO_free(mem); return ""; }
  BIO_set_flags(b64_bio, BIO_FLAGS_BASE64_NO_NL);
  BIO* chain = BIO_push(b64_bio, mem);
  BIO_write(chain, data, static_cast<int>(len));
  BIO_flush(chain);
  BUF_MEM* bptr = nullptr;
  BIO_get_mem_ptr(chain, &bptr);
  std::string out(bptr->data, bptr->length);
  BIO_free_all(chain);
  return out;
}

struct DialogResult { bool ok = false; std::wstring path; };

// 弹 IFileSaveDialog。成功返回 ok=true + path；取消或失败 ok=false。
DialogResult show_save_dialog(const std::wstring& default_name) {
  DialogResult r;
  auto co_init = []() -> std::function<void()> {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (hr == S_OK) return [] { CoUninitialize(); };
    return nullptr;  // S_FALSE 或 RPC_E_CHANGED_MODE：已初始化，不用 uninit
  };
  auto co_guard = co_init();

  IFileSaveDialog* dlg = nullptr;
  if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
    if (co_guard) co_guard();
    return r;
  }
  if (!default_name.empty()) {
    dlg->SetFileName(default_name.c_str());
    // 用户如果把扩展名删掉，这里补默认扩展名，避免存出没有后缀的文件
    auto dot = default_name.find_last_of(L'.');
    if (dot != std::wstring::npos && dot + 1 < default_name.size()) {
      dlg->SetDefaultExtension(default_name.substr(dot + 1).c_str());
    }
  }
  dlg->SetOptions(FOS_OVERWRITEPROMPT | FOS_FORCEFILESYSTEM);

  HRESULT hr = dlg->Show(g_shell_hwnd);
  if (SUCCEEDED(hr)) {
    IShellItem* item = nullptr;
    if (SUCCEEDED(dlg->GetResult(&item))) {
      PWSTR path = nullptr;
      if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        r.ok = true; r.path = path; CoTaskMemFree(path);
      }
      item->Release();
    }
  }
  dlg->Release();
  if (co_guard) co_guard();
  return r;
}

// 弹 IFileOpenDialog。filter_name 只用于显示，filter_spec 才是真正的过滤规则（如 "*.xlsx"）。
// 只传 filter_name 时从 "Excel (*.xlsx)" 这类写法里提取括号内容作为过滤规则。
DialogResult show_open_dialog(const std::wstring& filter_name, const std::wstring& filter_spec) {
  DialogResult r;
  std::wstring name = filter_name.empty() ? L"所有文件" : filter_name;
  std::wstring spec = filter_spec;
  if (spec.empty()) {
    auto lp = name.find(L'(');
    auto rp = lp == std::wstring::npos ? std::wstring::npos : name.find(L')', lp);
    if (lp != std::wstring::npos && rp != std::wstring::npos && rp > lp + 1) {
      spec = name.substr(lp + 1, rp - lp - 1);
      name = name.substr(0, lp);
      while (!name.empty() && (name.back() == L' ' || name.back() == L'\t')) name.pop_back();
    }
  }
  if (spec.empty()) spec = L"*.*";

  auto co_init = []() -> std::function<void()> {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (hr == S_OK) return [] { CoUninitialize(); };
    return nullptr;
  };
  auto co_guard = co_init();

  IFileOpenDialog* dlg = nullptr;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
    if (co_guard) co_guard();
    return r;
  }
  {
    // pszName / pszSpec 指向的字符串必须在 Show() 之前保持有效，所以用局部变量持有
    COMDLG_FILTERSPEC fs;
    fs.pszName = name.c_str();
    fs.pszSpec = spec.c_str();
    dlg->SetFileTypes(1, &fs);
    dlg->SetFileTypeIndex(1);
    dlg->SetOptions(FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);

    HRESULT hr = dlg->Show(g_shell_hwnd);
    if (SUCCEEDED(hr)) {
      IShellItem* item = nullptr;
      if (SUCCEEDED(dlg->GetResult(&item))) {
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
          r.ok = true; r.path = path; CoTaskMemFree(path);
        }
        item->Release();
      }
    }
  }
  dlg->Release();
  if (co_guard) co_guard();
  return r;
}

// 读整个文件（Excel 导入 ≤ 100MB）。空文件是合法的，不能和读取失败混为一谈。
enum class FileReadError { none, read_failed, file_too_large };
struct FileReadResult {
  std::vector<uint8_t> bytes;
  FileReadError error = FileReadError::none;
};

FileReadResult read_file_bytes(const std::wstring& path) {
  FileReadResult result;
  HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    result.error = FileReadError::read_failed;
    return result;
  }
  LARGE_INTEGER size{};
  if (!GetFileSizeEx(h, &size)) {
    CloseHandle(h);
    result.error = FileReadError::read_failed;
    return result;
  }
  if (size.QuadPart > 100LL * 1024 * 1024) {
    CloseHandle(h);
    result.error = FileReadError::file_too_large;
    return result;
  }
  result.bytes.resize(static_cast<size_t>(size.QuadPart));
  if (size.QuadPart > 0) {
    DWORD read = 0;
    if (!ReadFile(h, result.bytes.data(), static_cast<DWORD>(result.bytes.size()), &read, nullptr) ||
        static_cast<LONGLONG>(read) != size.QuadPart) {
      CloseHandle(h);
      result.bytes.clear();
      result.error = FileReadError::read_failed;
      return result;
    }
  }
  CloseHandle(h);
  return result;
}

bool write_file_bytes(const std::wstring& path, const uint8_t* data, size_t len) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DWORD written = 0;
  bool ok = (len == 0) || WriteFile(h, data, static_cast<DWORD>(len), &written, nullptr);
  CloseHandle(h);
  return ok;
}

// 同一个文件（读或写）共用一个串行 key；Windows 路径大小写不敏感，先折叠。
std::string normalize_resource_key(const std::wstring& path) {
  std::string key = w_to_u8(path);
  for (char& ch : key) {
    const unsigned char c = static_cast<unsigned char>(ch);
    if (c >= 'A' && c <= 'Z') ch = static_cast<char>(c - 'A' + 'a');
  }
  return key;
}

using NativeIoRequest = xiaotu::host::NativeIoRequest;
using NativeIoRegistry = xiaotu::host::NativeIoRequestRegistry;
using NativeIoTaskRunner = xiaotu::host::SerialTaskRunner;

NativeIoRegistry& native_io_registry() {
  static NativeIoRegistry registry;
  return registry;
}

NativeIoTaskRunner& native_io_runner() {
  static NativeIoTaskRunner runner(2);
  return runner;
}

struct NativeIoResultPayload {
  std::wstring json;
};

// 工作线程只做 UTF-8→UTF-16 和 PostMessage；WebView2（STA）调用留在 UI 线程。
void post_native_io_json(const std::string& json) {
  auto* payload = new NativeIoResultPayload{utf8_to_wide(json)};
  if (!g_shell_hwnd ||
      !PostMessageW(g_shell_hwnd.load(), kMsgNativeIoResult, 0,
                    reinterpret_cast<LPARAM>(payload))) {
    delete payload;
  }
}

double elapsed_ms(std::chrono::steady_clock::time_point from,
                  std::chrono::steady_clock::time_point to) {
  return std::chrono::duration<double, std::milli>(to - from).count();
}

nlohmann::json native_io_frame(const NativeIoRequest& request, const char* status,
                               const char* code, const std::string& message,
                               nlohmann::json payload, double queue_ms, double io_ms) {
  nlohmann::json frame = {
      {"event", xiaotu::host::kNativeIoEvent},
      {"request_id", request.id},
      {"op", request.op},
      {"status", status},
      {"code", code},
  };
  frame["timing"] = nlohmann::json::object();
  frame["timing"]["queue_ms"] = queue_ms;
  frame["timing"]["io_ms"] = io_ms;
  if (!message.empty()) frame["message"] = message;
  if (!payload.is_null()) frame["payload"] = std::move(payload);
  return frame;
}

// finish() 内部做「取消 / 完成」的原子判定；返回 nullptr 时结果必须丢弃。
void finish_native_io(const std::shared_ptr<NativeIoRequest>& request, const char* status,
                      const char* code, const std::string& message = {},
                      nlohmann::json payload = nlohmann::json::object(), double queue_ms = 0,
                      double io_ms = 0) {
  if (!native_io_registry().finish(request->id)) return;
  post_native_io_json(native_io_frame(*request, status, code, message, std::move(payload),
                                      queue_ms, io_ms)
                          .dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
}

void finish_native_io_error(const std::shared_ptr<NativeIoRequest>& request, const char* code,
                            const std::string& message) {
  finish_native_io(request, xiaotu::host::kNativeIoStatusError, code, message);
}

void finish_native_io_cancel(const std::shared_ptr<NativeIoRequest>& request) {
  finish_native_io(request, xiaotu::host::kNativeIoStatusCanceled,
                   xiaotu::host::kNativeIoCodeUserCancel);
}

// NativeIoHost —— native_io 异步 IPC 的触发端，暴露给前端做 WebView2 HostObject。
//
// DISPID 映射：
//   1 submit(requestIdUtf8, opUtf8, payloadJsonUtf8) → bool（只登记/弹对话框/入队，立即返回）
//   2 cancel(requestIdUtf8) → bool（标记作废，结果完成时丢弃）
//   3 openUrl(urlUtf8) → bool（内存级触发，保持同步通道）
//
// 方法只做「触发」：真正的整文件读写、base64 编解码在线程池里完成，结果统一用
// PostWebMessageAsJson 推回，前端按 request_id 匹配。不要在 Invoke 里等待 IO。
PARAMDATA kOneVariantParam[] = {
    {const_cast<OLECHAR*>(L"arg0"), VT_VARIANT},
};
PARAMDATA kThreeVariantParams[] = {
    {const_cast<OLECHAR*>(L"arg0"), VT_VARIANT},
    {const_cast<OLECHAR*>(L"arg1"), VT_VARIANT},
    {const_cast<OLECHAR*>(L"arg2"), VT_VARIANT},
};
METHODDATA kNativeIoMethods[] = {
    {const_cast<OLECHAR*>(L"submit"), kThreeVariantParams, 1, 0, CC_STDCALL, 3, DISPATCH_METHOD, VT_VARIANT},
    {const_cast<OLECHAR*>(L"cancel"), kOneVariantParam, 2, 1, CC_STDCALL, 1, DISPATCH_METHOD, VT_VARIANT},
    {const_cast<OLECHAR*>(L"openUrl"), kOneVariantParam, 3, 2, CC_STDCALL, 1, DISPATCH_METHOD, VT_VARIANT},
    // 兼容旧版服务端内嵌前端（壳与服务端可独立更新）：旧前端只认 saveFile/openFile。
    // 新前端不会调用这两个方法，耗时 IO 仍走 submit 的线程池路径。
    {const_cast<OLECHAR*>(L"saveFile"), kTwoVariantParams, 4, 3, CC_STDCALL, 2, DISPATCH_METHOD, VT_VARIANT},
    {const_cast<OLECHAR*>(L"openFile"), kTwoVariantParams, 5, 4, CC_STDCALL, 2, DISPATCH_METHOD, VT_VARIANT},
};
INTERFACEDATA kNativeIoInterface = {kNativeIoMethods, 5};

ITypeInfo* native_io_type_info() {
  static ITypeInfo* ti = []() -> ITypeInfo* {
    ITypeInfo* created = nullptr;
    if (FAILED(CreateDispTypeInfo(&kNativeIoInterface, LOCALE_USER_DEFAULT, &created))) {
      return nullptr;
    }
    return created;
  }();
  return ti;
}

class NativeIoHost : public IDispatch {
 public:
  NativeIoHost() : ref_(1) {}
  ~NativeIoHost() = default;

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IDispatch) {
      *ppv = static_cast<IDispatch*>(this); AddRef(); return S_OK;
    }
    *ppv = nullptr; return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&ref_)); }
  ULONG STDMETHODCALLTYPE Release() override {
    ULONG c = static_cast<ULONG>(InterlockedDecrement(&ref_));
    if (c == 0) delete this;
    return c;
  }
  HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT* ctinfo) override {
    if (!ctinfo) return E_POINTER;
    *ctinfo = native_io_type_info() ? 1 : 0;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT index, LCID, ITypeInfo** pp) override {
    if (!pp) return E_POINTER;
    if (index != 0) return DISP_E_BADINDEX;
    ITypeInfo* ti = native_io_type_info();
    if (!ti) return E_NOTIMPL;
    ti->AddRef();
    *pp = ti;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID, LPOLESTR* names, UINT count, LCID, DISPID* ids) override {
    static const wchar_t* kNames[] = { L"submit", L"cancel", L"openUrl", L"saveFile", L"openFile" };
    for (UINT i = 0; i < count; ++i) {
      ids[i] = DISPID_UNKNOWN;
      for (UINT j = 0; j < 5; ++j)
        if (wcscmp(names[i], kNames[j]) == 0) { ids[i] = static_cast<DISPID>(j + 1); break; }
      if (ids[i] == DISPID_UNKNOWN) return DISP_E_UNKNOWNNAME;
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE Invoke(DISPID dispid, REFIID, LCID, WORD flags, DISPPARAMS* params,
                                   VARIANT* result, EXCEPINFO*, UINT*) override {
    // 属性读取：返回绑定方法对象（见 BoundMethod 注释）
    if ((flags & DISPATCH_PROPERTYGET) && !(flags & (DISPATCH_METHOD | DISPATCH_PROPERTYPUT))) {
      if (dispid >= 1 && dispid <= 5) return make_bound_method(this, dispid, result);
      return DISP_E_MEMBERNOTFOUND;
    }
    auto set_str = [&](const std::string& s) -> HRESULT {
      if (!result) return S_OK;
      const std::wstring wide = utf8_to_wide(s);
      result->vt = VT_BSTR;
      result->bstrVal = SysAllocString(wide.c_str());
      return result->bstrVal ? S_OK : E_OUTOFMEMORY;
    };
    auto set_bool = [&](bool b) -> HRESULT {
      if (!result) return S_OK;
      result->vt = VT_BOOL;
      result->boolVal = b ? VARIANT_TRUE : VARIANT_FALSE;
      return S_OK;
    };
    // DISPPARAMS 参数倒序：rgvarg[0] 是最后一个参数
    auto arg = [&](int idx) -> std::string {
      if (!params || idx < 0 || static_cast<int>(idx) >= static_cast<int>(params->cArgs)) return "";
      VARIANT* v = &params->rgvarg[params->cArgs - 1 - idx];
      if (v->vt == VT_BSTR) return w_to_u8(v->bstrVal ? v->bstrVal : L"");
      return "";
    };

    switch (dispid) {
      case 1: {  // submit(request_id, op, payload_json) → bool
        const std::string request_id = arg(0);
        const std::string op = arg(1);
        const std::string payload_text = arg(2);
        auto request = native_io_registry().begin(request_id, op);
        if (!request) return set_bool(false);  // 空 ID 或重复 ID：拒绝登记

        nlohmann::json payload = nlohmann::json::object();
        try {
          if (!payload_text.empty()) payload = nlohmann::json::parse(payload_text);
        } catch (const nlohmann::json::exception&) {
          finish_native_io_error(request, xiaotu::host::kNativeIoCodeInvalidRequest,
                                 "请求参数不是合法 JSON");
          return set_bool(false);
        }
        if (!payload.is_object()) payload = nlohmann::json::object();

        if (op == "openFile") {
          const std::string filter_name = payload.value("filter_name", std::string());
          const std::string filter_spec = payload.value("filter_spec", std::string());
          // 模态对话框留在 UI 线程；选完文件后立刻返回，读文件进线程池。
          DialogResult dialog = show_open_dialog(u8_to_w(filter_name), u8_to_w(filter_spec));
          if (!dialog.ok) {
            finish_native_io_cancel(request);
            return set_bool(true);
          }
          const std::wstring path = dialog.path;
          const std::string key = normalize_resource_key(path);
          const auto queued_at = std::chrono::steady_clock::now();
          native_io_runner().post(key, [request, path, queued_at] {
            if (!native_io_registry().is_live(request->id)) {
              native_io_registry().finish(request->id);
              return;
            }
            const auto started_at = std::chrono::steady_clock::now();
            FileReadResult read = read_file_bytes(path);
            if (read.error == FileReadError::file_too_large) {
              finish_native_io_error(request, xiaotu::host::kNativeIoCodeFileTooLarge,
                                     "文件超过 100MB 上限");
              return;
            }
            if (read.error != FileReadError::none) {
              finish_native_io_error(request, xiaotu::host::kNativeIoCodeReadFailed,
                                     "读取文件失败");
              return;
            }
            std::wstring filename = path;
            const auto slash = filename.find_last_of(L"\\/");
            if (slash != std::wstring::npos) filename = filename.substr(slash + 1);
            nlohmann::json out = {
                {"name", w_to_u8(filename)},
                {"base64", base64_encode(read.bytes.data(), read.bytes.size())},
                {"size", read.bytes.size()},
            };
            finish_native_io(request, xiaotu::host::kNativeIoStatusOk,
                             xiaotu::host::kNativeIoCodeOk, "", std::move(out),
                             elapsed_ms(queued_at, started_at),
                             elapsed_ms(started_at, std::chrono::steady_clock::now()));
          });
          return set_bool(true);
        }

        if (op == "saveFile") {
          const std::string filename = payload.value("filename", std::string());
          const std::string base64 = payload.value("base64", std::string());
          if (filename.empty()) {
            finish_native_io_error(request, xiaotu::host::kNativeIoCodeInvalidRequest,
                                   "缺少文件名");
            return set_bool(false);
          }
          // 对话框只用到文件名；base64 解码与写盘都在线程池里做。
          DialogResult dialog = show_save_dialog(u8_to_w(filename));
          if (!dialog.ok) {
            finish_native_io_cancel(request);
            return set_bool(true);
          }
          const std::wstring path = dialog.path;
          const std::string key = normalize_resource_key(path);
          const auto queued_at = std::chrono::steady_clock::now();
          native_io_runner().post(key, [request, path, base64, queued_at] {
            if (!native_io_registry().is_live(request->id)) {
              native_io_registry().finish(request->id);
              return;
            }
            const auto started_at = std::chrono::steady_clock::now();
            bool decode_ok = false;
            std::vector<uint8_t> bytes = base64_decode(base64, &decode_ok);
            if (!decode_ok) {
              finish_native_io_error(request, xiaotu::host::kNativeIoCodeDecodeFailed,
                                     "导出内容不是合法的 base64");
              return;
            }
            if (!write_file_bytes(path, bytes.data(), bytes.size())) {
              finish_native_io_error(request, xiaotu::host::kNativeIoCodeWriteFailed,
                                     "写入文件失败");
              return;
            }
            nlohmann::json out = {{"bytes", bytes.size()}};
            finish_native_io(request, xiaotu::host::kNativeIoStatusOk,
                             xiaotu::host::kNativeIoCodeOk, "", std::move(out),
                             elapsed_ms(queued_at, started_at),
                             elapsed_ms(started_at, std::chrono::steady_clock::now()));
          });
          return set_bool(true);
        }

        finish_native_io_error(request, xiaotu::host::kNativeIoCodeUnknownOp,
                               "未知的 native_io 操作");
        return set_bool(false);
      }
      case 2: {  // cancel(request_id) → bool
        return set_bool(native_io_registry().cancel(arg(0)));
      }
      case 3: {  // openUrl(url) → bool：用系统默认浏览器打开（发行说明等外链）
        const std::string url = arg(0);
        if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0) return set_bool(false);
        HINSTANCE r = ShellExecuteW(nullptr, L"open", u8_to_w(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return set_bool(reinterpret_cast<INT_PTR>(r) > 32);
      }
      case 4: {  // 兼容旧前端：saveFile(filename, contentBase64) → bool
        std::wstring name = u8_to_w(arg(0));
        const std::string b64 = arg(1);
        bool decode_ok = false;
        auto bytes = base64_decode(b64, &decode_ok);
        if (!b64.empty() && !decode_ok) return set_bool(false);
        if (name.empty()) return set_bool(false);
        DialogResult dialog = show_save_dialog(name);
        if (!dialog.ok) return set_bool(false);
        return set_bool(write_file_bytes(dialog.path, bytes.data(), bytes.size()));
      }
      case 5: {  // 兼容旧前端：openFile(filterName, filterSpec) → JSON
        DialogResult dialog = show_open_dialog(u8_to_w(arg(0)), u8_to_w(arg(1)));
        if (!dialog.ok) return set_str("{\"ok\":false}");
        FileReadResult read = read_file_bytes(dialog.path);
        if (read.error != FileReadError::none) {
          return set_str("{\"ok\":false,\"error\":\"read_failed\"}");
        }
        std::wstring filename = dialog.path;
        const auto slash = filename.find_last_of(L"\\/");
        if (slash != std::wstring::npos) filename = filename.substr(slash + 1);
        nlohmann::json j = {
            {"ok", true},
            {"name", w_to_u8(filename)},
            {"base64", base64_encode(read.bytes.data(), read.bytes.size())},
            {"size", read.bytes.size()},
        };
        return set_str(j.dump());
      }
      default: return DISP_E_MEMBERNOTFOUND;
    }
  }

 private:
  LONG ref_ = 1;
};

// 按打印布局创建 WebView2 打印设置。前端传来的 paper 即 /api/print/render 的
// layout：width_mm / height_mm / margin_mm 已按横纵向换算好。PrintToPdf 的
// 页面尺寸与边距单位是英寸；fit-width 缩放已由前端 CSS zoom 完成，这里固定
// ScaleFactor=1.0，避免再缩一次。
//
// 纸型校验与 mm→pt 换算走 shell/common/host_contract.h，与 macOS 壳同一份实现：
// 参数越界时不再静默套用（会打出尺寸不对的 PDF），而是返回 nullptr 并带上错误码，
// 由调用方推送 printPdf error 事件。paper 缺字段时保持旧行为（用默认纸型）。
ICoreWebView2PrintSettings* make_print_settings(ICoreWebView2Environment* env,
                                                const nlohmann::json& paper,
                                                std::string* failure_code) {
  if (!env || !paper.is_object()) return nullptr;

  const bool has_paper = paper.contains("width_mm") && paper["width_mm"].is_number() &&
                         paper.contains("height_mm") && paper["height_mm"].is_number();
  xiaotu::host::PaperSpec spec;
  if (has_paper) {
    xiaotu::host::PaperFailure failure;
    const double margin_mm =
        paper.contains("margin_mm") && paper["margin_mm"].is_number()
            ? paper["margin_mm"].get<double>()
            : 0.0;
    const bool landscape = paper.value("landscape", false);
    if (!xiaotu::host::make_paper_spec(paper["width_mm"].get<double>(),
                                       paper["height_mm"].get<double>(), margin_mm, landscape,
                                       spec, failure)) {
      if (failure_code) *failure_code = failure.code;
      return nullptr;
    }
  }

  ICoreWebView2Environment6* env6 = nullptr;
  if (FAILED(env->QueryInterface(IID_PPV_ARGS(&env6))) || !env6) return nullptr;
  ICoreWebView2PrintSettings* settings = nullptr;
  const HRESULT hr = env6->CreatePrintSettings(&settings);
  env6->Release();
  if (FAILED(hr) || !settings) return nullptr;

  if (has_paper) {
    // PaperSpec 用磅；WebView2 用英寸（1 in = 72 pt）。
    constexpr double kPtPerInch = 72.0;
    settings->put_PageWidth(spec.width_pt / kPtPerInch);
    settings->put_PageHeight(spec.height_pt / kPtPerInch);
    const double margin = spec.margin_pt / kPtPerInch;
    settings->put_MarginLeft(margin);
    settings->put_MarginRight(margin);
    settings->put_MarginTop(margin);
    settings->put_MarginBottom(margin);
  }
  settings->put_ScaleFactor(1.0);
  settings->put_ShouldPrintHeaderAndFooter(FALSE);
  return settings;
}

// PrintToPdf 回调 —— 通知前端导出完成/失败
class PrintToPdfCompleted final
    : public ICoreWebView2PrintToPdfCompletedHandler {
 public:
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == __uuidof(ICoreWebView2PrintToPdfCompletedHandler)) {
      *ppv = static_cast<ICoreWebView2PrintToPdfCompletedHandler*>(this); AddRef(); return S_OK;
    }
    *ppv = nullptr; return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&ref_)); }
  ULONG STDMETHODCALLTYPE Release() override {
    ULONG c = static_cast<ULONG>(InterlockedDecrement(&ref_));
    if (c == 0) delete this;
    return c;
  }
  HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode, BOOL result) override {
    const char* code = SUCCEEDED(errorCode) && result ? "ok" : "error";
    nlohmann::json j = {{"event", "printPdf"}, {"code", code}};
    post_web_message_json(j.dump());
    return S_OK;
  }

 private:
  LONG ref_ = 1;
};

// WebMessageReceived handler —— 前端用 chrome.webview.postMessage({kind:"printPdf",...}) 发出的消息。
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
      *ppv = static_cast<ICoreWebView2WebMessageReceivedEventHandler*>(this); AddRef(); return S_OK;
    }
    *ppv = nullptr; return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&ref_)); }
  ULONG STDMETHODCALLTYPE Release() override {
    ULONG c = static_cast<ULONG>(InterlockedDecrement(&ref_));
    if (c == 0) delete this;
    return c;
  }
  HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, ICoreWebView2WebMessageReceivedEventArgs* args) override {
    (void)sender;
    // 前端既可能 postMessage(JSON 字符串)，也可能 postMessage(对象)。
    // TryGetWebMessageAsString 只对「字符串消息」成功；对象消息必须用 get_WebMessageAsJson，
    // 否则对象消息会被当成失败直接丢弃（PDF 导出点了没反应就是这么来的）。
    std::string msg;
    PWSTR raw = nullptr;
    if (SUCCEEDED(args->TryGetWebMessageAsString(&raw)) && raw) {
      msg = w_to_u8(raw);
      CoTaskMemFree(raw);
    } else {
      raw = nullptr;
      if (FAILED(args->get_WebMessageAsJson(&raw)) || !raw) return S_OK;
      msg = w_to_u8(raw);
      CoTaskMemFree(raw);
    }

    try {
      auto j = nlohmann::json::parse(msg);
      std::string kind = j.value("kind", "");
      if (kind == "printPdf") {
        // 前端传来 { filename, paper }，用 WebView2.PrintToPdf（ICoreWebView2_7）把当前页面渲染成 PDF
        std::string fname_utf8 = j.value("filename", "导出.pdf");
        std::wstring fname = u8_to_w(fname_utf8);
        DialogResult dr = show_save_dialog(fname);
        if (!dr.ok) return S_OK;
        // QI 到 ICoreWebView2_7 才能调 PrintToPdf
        ICoreWebView2_7* wv7 = nullptr;
        if (SUCCEEDED(webview_->QueryInterface(IID_PPV_ARGS(&wv7)))) {
          const nlohmann::json paper =
              j.contains("paper") && j["paper"].is_object() ? j["paper"] : nlohmann::json::object();
          std::string paper_error;
          ICoreWebView2PrintSettings* settings = make_print_settings(env_, paper, &paper_error);
          if (!paper_error.empty()) {
            // 纸型参数非法：不生成尺寸错误的 PDF，直接把稳定错误码推回前端。
            nlohmann::json err = {
                {"event", "printPdf"}, {"code", "error"}, {"message", paper_error}};
            post_web_message_json(err.dump());
            wv7->Release();
            return S_OK;
          }
          wv7->PrintToPdf(dr.path.c_str(), settings, new PrintToPdfCompleted());
          if (settings) settings->Release();
          wv7->Release();
        } else {
          nlohmann::json err = {{"event", "printPdf"}, {"code", "error"}, {"message", "no_wv7"}};
          post_web_message_json(err.dump());
        }
      }
    } catch (...) { /* JSON 解析失败忽略 */ }
    return S_OK;
  }

 private:
  LONG ref_ = 1;
  ICoreWebView2* webview_;
  ICoreWebView2Environment* env_ = nullptr;
};

// ---------- 启动参数与窗口状态 ----------
UINT g_startup_timeout_ms = kDefaultStartupTimeoutMs;
// 单实例互斥体句柄，进程存活期间一直持有。
HANDLE g_instance_mutex = nullptr;

// 服务端可能输出 UTF-8 或 GBK：先按 UTF-8 严格解码，失败再按系统代码页。
std::wstring decode_output(const std::string& bytes) {
  return win_encoding::utf8_to_wide(win_encoding::decode_strict_utf8_or_acp(bytes));
}

void show_error(const std::wstring& text, UINT icon = MB_ICONERROR) {
  MessageBoxW(g_app.hwnd, text.c_str(), kWindowTitle, MB_OK | icon);
}

// 关于框：版本与构建号是编译期宏（CMakeLists 注入，与更新引擎上报值同源），
// 直接读 exe 版本资源的话第四段恒为 0，会把构建号显示成丢失。
std::wstring output_tail(size_t limit = 1200) {
  std::lock_guard<std::mutex> lock(g_app.output_mutex);
  if (g_app.output_bytes.size() <= limit) return decode_output(g_app.output_bytes);
  return decode_output(g_app.output_bytes.substr(g_app.output_bytes.size() - limit));
}

// ---------- 启动参数 ----------

bool parse_timeout_seconds(const wchar_t* text, UINT* out_ms) {
  if (!text || !*text) return false;
  wchar_t* end = nullptr;
  long value = wcstol(text, &end, 10);
  if (end == text || *end != L'\0') return false;
  if (value <= 0 || value > static_cast<long>(kMaxStartupTimeoutMs / 1000)) return false;
  UINT ms = static_cast<UINT>(value) * 1000;
  if (ms < kMinStartupTimeoutMs) return false;
  *out_ms = ms;
  return true;
}

// 优先级：--startup-timeout <秒> > XIAOTU_SHELL_STARTUP_TIMEOUT > 默认 30 秒。
void resolve_startup_timeout() {
  UINT ms = 0;
  wchar_t env[32] = {};
  DWORD n = GetEnvironmentVariableW(L"XIAOTU_SHELL_STARTUP_TIMEOUT", env, 32);
  if (n > 0 && n < 32 && parse_timeout_seconds(env, &ms)) g_startup_timeout_ms = ms;

  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (!argv) return;
  for (int i = 1; i < argc; ++i) {
    if (wcscmp(argv[i], L"--startup-timeout") == 0 && i + 1 < argc) {
      if (parse_timeout_seconds(argv[i + 1], &ms)) {
        g_startup_timeout_ms = ms;
      } else {
        std::wstring msg = L"--startup-timeout 参数无效：";
        msg += argv[i + 1];
        msg += L"\n应为 1–600 的秒数，已沿用当前值 "
               + std::to_wstring(g_startup_timeout_ms / 1000) + L" 秒。";
        MessageBoxW(nullptr, msg.c_str(), kWindowTitle, MB_OK | MB_ICONWARNING);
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

// ---------- 子进程 ----------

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

bool launch_server(std::wstring* error) {
  const std::wstring dir = exe_directory();
  if (dir.empty()) {
    *error = L"无法确定程序所在目录。";
    return false;
  }
  const std::wstring exe = dir + L"\\xiaotu-server.exe";
  if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
    *error = L"与 xiaotu-shell.exe 同目录下找不到 xiaotu-server.exe。\n\n"
             L"请把壳放在服务端程序旁边（例如解压后的分发包目录）再运行。";
    return false;
  }

  SECURITY_ATTRIBUTES sa{};
  sa.nLength = sizeof(sa);
  sa.bInheritHandle = TRUE;

  HANDLE read_end = nullptr;
  HANDLE write_end = nullptr;
  if (!CreatePipe(&read_end, &write_end, &sa, 0)) {
    *error = L"创建输出管道失败。";
    return false;
  }
  SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);

  HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                           OPEN_EXISTING, 0, nullptr);

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  si.hStdInput = nul;
  si.hStdOutput = write_end;
  si.hStdError = write_end;

  PROCESS_INFORMATION pi{};
  std::wstring cmdline = L"\"" + exe + L"\"";
  std::vector<wchar_t> cmd(cmdline.begin(), cmdline.end());
  cmd.push_back(L'\0');

  // CREATE_NO_WINDOW：不闪控制台窗口；CREATE_NEW_PROCESS_GROUP 便于以后加优雅退出。
  // 显式传环境块（CREATE_UNICODE_ENVIRONMENT）：见 child_environment 的交接隔离说明。
  std::vector<wchar_t> child_env = child_environment();
  BOOL ok = CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                           CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP |
                               CREATE_UNICODE_ENVIRONMENT,
                           child_env.empty() ? nullptr : child_env.data(),
                           dir.c_str(), &si, &pi);
  CloseHandle(write_end);
  if (nul != INVALID_HANDLE_VALUE && nul != nullptr) CloseHandle(nul);

  if (!ok) {
    CloseHandle(read_end);
    *error = L"启动 xiaotu-server.exe 失败（错误码 " + std::to_wstring(GetLastError()) + L"）。";
    return false;
  }

  CloseHandle(pi.hThread);
  g_app.child = pi.hProcess;
  g_app.stdout_read = read_end;

  // 放进 job：壳异常退出时子进程也会被系统回收（job 只装 server 进程树）。
  // BREAKAWAY_OK 与 KILL_ON_JOB_CLOSE 并存：万一壳自身被外部 job 包裹
  // （启动器/沙箱类软件），更新触发的 setup.exe 仍可用
  // CREATE_BREAKAWAY_FROM_JOB 脱离，不被壳的退出连带处决。
  g_app.job = CreateJobObjectW(nullptr, nullptr);
  if (g_app.job) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
    info.BasicLimitInformation.LimitFlags =
        JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_BREAKAWAY_OK;
    SetInformationJobObject(g_app.job, JobObjectExtendedLimitInformation, &info, sizeof(info));
    AssignProcessToJobObject(g_app.job, pi.hProcess);
  }
  return true;
}

// 结构化握手优先：服务端写的一行 XIAOTU_ENDPOINT {...}（解析见 shell/common/endpoint.h）。
// pid 必须与本次拉起的子进程一致，防止误用别的实例残留的输出。
bool extract_endpoint(const std::string& data, std::wstring* url) {
  const xiaotu::host::Endpoint ep = xiaotu::host::parse_endpoint(data);
  if (!ep.ok) return false;
  if (ep.pid != 0 && g_app.child != nullptr) {
    const auto child_pid = static_cast<unsigned long long>(GetProcessId(g_app.child));
    if (ep.pid != child_pid) return false;
  }
  *url = win_encoding::utf8_to_wide(ep.url);
  return true;
}

// 旧版服务端没有握手行时的回退：从输出里找一次性访问地址 http://.../#t=<hex>。
bool extract_url(const std::string& data, std::wstring* url) {
  const std::string marker = "/#t=";
  size_t marker_pos = data.find(marker);
  if (marker_pos == std::string::npos) return false;
  size_t start = data.rfind("http://", marker_pos);
  if (start == std::string::npos) return false;
  size_t end = marker_pos + marker.size();
  while (end < data.size() && isxdigit(static_cast<unsigned char>(data[end]))) ++end;
  if (end == marker_pos + marker.size()) return false;  // token 为空，继续等
  std::string ascii = data.substr(start, end - start);
  *url = win_encoding::utf8_to_wide(ascii);
  return true;
}

void start_reader() {
  g_app.reader = std::thread([] {
    std::string acc;
    bool reported = false;
    for (;;) {
      char chunk[4096];
      DWORD got = 0;
      if (!ReadFile(g_app.stdout_read, chunk, sizeof(chunk), &got, nullptr) || got == 0) break;
      acc.append(chunk, got);
      {
        std::lock_guard<std::mutex> lock(g_app.output_mutex);
        g_app.output_bytes.append(chunk, got);
        if (g_app.output_bytes.size() > 8192) {
          g_app.output_bytes.erase(0, g_app.output_bytes.size() - 8192);
        }
      }
      if (!reported) {
        std::wstring url;
        if (extract_endpoint(acc, &url) || extract_url(acc, &url)) {
          reported = true;
          auto* heap = new std::wstring(url);
          if (!PostMessageW(g_app.hwnd, kMsgServerUrl, 0, reinterpret_cast<LPARAM>(heap))) {
            delete heap;
          }
        }
      }
    }
    if (!g_app.stopping.load()) {
      PostMessageW(g_app.hwnd, kMsgServerExited, 0, 0);
    }
  });
}

// ---------- WebView2 ----------

void resize_webview() {
  if (!g_app.controller_ready || !g_app.controller) return;
  RECT rc{};
  GetClientRect(g_app.hwnd, &rc);
  g_app.controller->put_Bounds(rc);
}

class NavigationCompleted
    : public ICoreWebView2NavigationCompletedEventHandler {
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

  HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2*,
                                   ICoreWebView2NavigationCompletedEventArgs* args) override {
    BOOL success = FALSE;
    if (args != nullptr) args->get_IsSuccess(&success);
    app_->navigation_ok = success != FALSE;
    app_->navigation_completed = true;
    boot_log(app_->navigation_ok.load() ? L"导航完成" : L"导航失败");
    return S_OK;
  }

 private:
  LONG ref_ = 1;
  AppState* app_;
};

void navigate_when_ready(const std::wstring& url) {
  g_app.pending_url = url;
  if (!g_app.controller_ready || !g_app.webview || g_app.navigated) return;
  g_app.navigated = true;
  boot_log(L"导航开始");
  g_app.webview->Navigate(url.c_str());
}

// HRESULT 统一按 8 位十六进制输出：0x80070002 不能按十进制拼成 0x2147942402。
std::wstring hresult_hex(HRESULT hr) {
  wchar_t buf[16];
  swprintf_s(buf, L"%08X", static_cast<unsigned>(hr));
  return buf;
}

class ControllerCompleted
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
    ULONG count = static_cast<ULONG>(InterlockedDecrement(&ref_));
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
    boot_log(L"WebView2就绪");
    // 给前端暴露 updater_win HostObject：
    //   window.chrome.webview.hostObjects.updater_win.checkNow() / .statusJson() 等
    // WebView2 的 AddHostObjectToScript 接收 IDispatch*（VARIANT 的 vt=VT_DISPATCH），
    // 失败时我们 Release 让它 refcount 归零自动 delete（UpdaterHost 的 Release 做）。
    {
      VARIANT v{};
      v.vt = VT_DISPATCH;
      v.pdispVal = new UpdaterHost();
      std::wstring name = L"updater_win";
      HRESULT hr = app_->webview->AddHostObjectToScript(name.c_str(), &v);
      if (FAILED(hr)) {
        // AddHostObjectToScript 失败时不接管引用，手动 Release 回收。
        v.pdispVal->Release();
      }
    }
    // 给前端暴露 native_io HostObject —— 异步文件 IO 的触发端：
    //   hostObjects.native_io.submit(requestId, op, payloadJson) / cancel(requestId)
    //   结果由 PostWebMessageAsJson 推回，前端按 request_id 匹配（web/app/native_io.js）。
    {
      VARIANT v{};
      v.vt = VT_DISPATCH;
      v.pdispVal = new NativeIoHost();
      std::wstring name = L"native_io";
      HRESULT hr = app_->webview->AddHostObjectToScript(name.c_str(), &v);
      if (FAILED(hr)) v.pdispVal->Release();
    }
    // 注册 WebMessageReceived —— 前端用 chrome.webview.postMessage({...}) 发的消息。
    //   { kind: "printPdf", filename, paper } → 原生用 PrintToPdf 把当前页面渲染成 PDF
    app_->webview->add_WebMessageReceived(new WebMessageReceivedHandler(app_->webview, app_->env), nullptr);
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

class EnvironmentCompleted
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
    ULONG count = static_cast<ULONG>(InterlockedDecrement(&ref_));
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
    HRESULT hr = env->CreateCoreWebView2Controller(
        app_->hwnd, new ControllerCompleted(app_));
    if (FAILED(hr)) {
      show_error(L"创建 WebView2 控制器失败（HRESULT 0x" + hresult_hex(hr) + L"）。");
    }
    return S_OK;
  }

 private:
  LONG ref_ = 1;
  AppState* app_;
};

// WebView2 的用户数据目录沿用服务端应用数据目录下的子目录。
std::wstring webview_user_data_dir() {
  std::wstring dir = app_data_dir() + L"\\webview2";
  ensure_directory(dir);  // 已存在时返回 ERROR_ALREADY_EXISTS，忽略
  return dir;
}

bool init_webview() {
  std::wstring user_data = webview_user_data_dir();
  // 诊断/自动化用：允许通过环境变量追加 WebView2 浏览器参数（如 --remote-debugging-port），
  // 默认不设置时行为与之前完全一致。
  Microsoft::WRL::ComPtr<CoreWebView2EnvironmentOptions> options;
  wchar_t extra_args[1024] = {};
  const DWORD extra_len =
      GetEnvironmentVariableW(L"XIAOTU_SHELL_WEBVIEW2_ARGS", extra_args, static_cast<DWORD>(std::size(extra_args)));
  if (extra_len > 0 && extra_len < std::size(extra_args)) {
    options = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
    options->put_AdditionalBrowserArguments(extra_args);
  }
  HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
      nullptr, user_data.c_str(), options.Get(), new EnvironmentCompleted(&g_app));
  if (FAILED(hr)) {
    show_error(L"无法创建 WebView2 环境（HRESULT 0x" + hresult_hex(hr) +
               L"）。\n\n本机需要 WebView2 Runtime：\n"
               L"https://go.microsoft.com/fwlink/p/?LinkId=2124703");
    return false;
  }
  return true;
}

// ---------- 窗口 ----------

void shutdown_child() {
  g_app.stopping.store(true);
  if (g_app.job) {
    // KILL_ON_JOB_CLOSE：关闭 job 句柄会带走子进程及其可能的子进程。
    CloseHandle(g_app.job);
    g_app.job = nullptr;
  }
  if (g_app.child) {
    DWORD wait = WaitForSingleObject(g_app.child, 0);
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

LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  switch (msg) {
    case WM_SIZE:
      resize_webview();
      return 0;

    case kMsgServerUrl: {
      std::wstring* url = reinterpret_cast<std::wstring*>(lparam);
      if (url) {
        boot_log(L"拿到访问地址");
        KillTimer(hwnd, kTimerStartup);
        navigate_when_ready(*url);
        delete url;
      }
      return 0;
    }

    case kMsgServerExited: {
      // 无论是否已导航都记退出码：已导航后服务端崩溃同样需要排错线索。
      DWORD code = 0;
      if (g_app.child) GetExitCodeProcess(g_app.child, &code);
      std::wstring stage = L"server已退出 退出码=" + std::to_wstring(code);
      boot_log(stage.c_str());
      if (!g_app.navigated) {
        KillTimer(hwnd, kTimerStartup);
        report_handoff_failure(L"服务端未能启动");
        std::wstring text = L"服务端未能启动（退出码 " + std::to_wstring(code) +
                            L"），没有给出访问地址。\n\n"
                            L"常见原因：数据目录不可写、数据库被其他实例占用、"
                            L"配置文件有误。\n\n最后输出：\n" + output_tail();
        show_error(text);
        DestroyWindow(hwnd);
      }
      return 0;
    }

    case kMsgUpdateGuide:
      xiaotu::shell::prompt_manual_install_if_needed(hwnd, wparam != 0);
      return 0;

    case WM_TIMER:
      if (wparam == kTimerStartup && !g_app.navigated) {
        KillTimer(hwnd, kTimerStartup);
        boot_log(L"启动超时");
        report_handoff_failure(L"等待服务端启动超时");
        show_error(L"等待服务端启动超时（" + std::to_wstring(g_startup_timeout_ms / 1000) +
                   L" 秒）。\n\n可用 --startup-timeout <秒> 或环境变量 "
                   L"XIAOTU_SHELL_STARTUP_TIMEOUT 调整等待上限。\n\n最后输出：\n" +
                   output_tail());
        DestroyWindow(hwnd);
      } else if (wparam == kTimerUiHeartbeat) {
        // 诊断用：native_io 大文件 IO 期间该计时器应持续触发。
        static unsigned long long heartbeat_seq = 0;
        boot_log((L"UI心跳 seq=" + std::to_wstring(++heartbeat_seq)).c_str());
      }
      return 0;

    case kMsgUpdateEvent: {
      // 更新桥的结果统一在这里落地：此刻在 UI 线程，可以安全操作 WebView2。
      std::unique_ptr<UpdateEventPayload> payload(
          reinterpret_cast<UpdateEventPayload*>(lparam));
      if (payload) {
        nlohmann::json j;
        j["event"] = payload->event;
        j["code"] = payload->code;
        j["detail"] = payload->detail;
        try {
          j["status"] = nlohmann::json::parse(payload->status_json);
        } catch (const nlohmann::json::exception&) {
          j["status"] = nlohmann::json::object();
        }
        // detail/status 万一含非法 UTF-8，dump 不能抛到窗口过程里（否则直接 terminate）。
        post_web_message_json(
            j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
      }
      return 0;
    }

    case kMsgNativeIoResult: {
      // 工作线程只 PostMessage；WebView2 调用在这里统一落到 UI 线程。
      std::unique_ptr<NativeIoResultPayload> payload(
          reinterpret_cast<NativeIoResultPayload*>(lparam));
      if (payload) {
        std::lock_guard<std::mutex> lock(g_webview_mutex);
        if (g_webview_for_post) {
          g_webview_for_post->PostWebMessageAsJson(payload->json.c_str());
        }
      }
      return 0;
    }

    case WM_CLOSE:
      DestroyWindow(hwnd);
      return 0;

    case WM_DESTROY:
      save_window_state(hwnd);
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
      return 0;

    default:
      break;
  }
  return DefWindowProcW(hwnd, msg, wparam, lparam);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
  xiaotu::shell::boot_log_init();
  boot_log(L"WinMain入口");
  // 更新模块的 log_info/log_warn 落盘（GUI 子系统无 stderr，不初始化日志即全丢）。
  // 与 server 分文件写（shell.log），避免两进程各自轮转同一 app.log 竞态。
  {
    std::wstring logs_dir = app_data_dir() + L"\\logs";
    ensure_directory(logs_dir);
    xiaotu::init_logging(xiaotu::LogOptions{
        .directory = std::filesystem::path(win_encoding::wide_to_utf8(logs_dir)),
        .file_name = "shell.log"});
  }
  // 更新兜底命令行：看门狗模式直接在这里分流，不建窗口、不抢单实例互斥体；
  // 普通启动记住 --update-failed-guide，稍后在 UI 线程弹手动安装引导。
  bool guide_forced = false;
  {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
      bool watchdog = false;
      DWORD parent_pid = 0;
      for (int i = 1; i < argc; ++i) {
        if (_wcsicmp(argv[i], L"--update-failed-guide") == 0) guide_forced = true;
        if (_wcsicmp(argv[i], L"--update-watchdog") == 0) {
          watchdog = true;
          if (i + 1 < argc) parent_pid = static_cast<DWORD>(_wtoi(argv[i + 1]));
        }
      }
      LocalFree(argv);
      if (watchdog) {
        const bool ok = xiaotu::shell::run_update_watchdog(
            xiaotu::shell::exe_directory() + L"\\xiaotu-shell.exe", parent_pid);
        return ok ? 0 : 1;
      }
    }
  }

  SetProcessDPIAware();
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

  resolve_startup_timeout();

  // 单实例：Local\ 命名互斥体按登录会话隔离（不同用户/RDP 会话互不影响），
  // 已存在时把旧窗口提到前台再退出，避免两个壳各起一个服务端抢同一数据目录。
  g_instance_mutex = CreateMutexW(nullptr, TRUE, kInstanceMutexName);
  if (g_instance_mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
    activate_existing_instance();
    CloseHandle(g_instance_mutex);
    g_instance_mutex = nullptr;
    CoUninitialize();
    return 0;
  }

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.style = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = window_proc;
  wc.hInstance = instance;
  // 资源 ID 1 是 shell/win/version.rc.in 里 "1 ICON" 嵌进去的那份图标（候选 A）。
  // 不设 hIcon/hIconSm 时，标题栏与任务栏按钮画的是系统默认图标，只有资源管理器、
  // 桌面/开始菜单快捷方式读 exe 资源段，表现为「换了图标但不彻底」。
  wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
  // 小图标不能复用 LoadIconW：它固定按 SM_CXICON（通常 32px）取，高 DPI 下再被
  // 下采样到 16px 会发糊；LoadImageW 按 SM_CXSMICON/SM_CYSMICON 直接取对应尺寸。
  wc.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                             GetSystemMetrics(SM_CXSMICON),
                                             GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
  wc.lpszClassName = kWindowClass;
  if (!RegisterClassExW(&wc)) {
    MessageBoxW(nullptr, L"注册窗口类失败。", kWindowTitle, MB_OK | MB_ICONERROR);
    CoUninitialize();
    return 1;
  }

  // 恢复上次的窗口位置与大小；越界（换显示器/分辨率变小）时用默认值。
  const WindowState placement = load_window_state();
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

  // 不设原生菜单栏：界面全部交给 WebView，与 macOS 壳一致；
  // 「关于」信息在应用内「系统→关于与诊断」页查看。
  g_app.hwnd = CreateWindowExW(0, kWindowClass, kWindowTitle, WS_OVERLAPPEDWINDOW, x, y, width,
                               height, nullptr, nullptr, instance, nullptr);
  if (!g_app.hwnd) {
    MessageBoxW(nullptr, L"创建窗口失败。", kWindowTitle, MB_OK | MB_ICONERROR);
    CoUninitialize();
    return 1;
  }

  if (placement.valid && placement.maximized) {
    ShowWindow(g_app.hwnd, SW_SHOWMAXIMIZED);
  } else {
    ShowWindow(g_app.hwnd, show == 0 ? SW_SHOWNORMAL : show);
  }
  UpdateWindow(g_app.hwnd);
  boot_log(L"窗口已显示");

  std::wstring error;
  if (!launch_server(&error)) {
    boot_log(L"server启动失败");
    report_handoff_failure(L"启动 xiaotu-server.exe 失败");
    show_error(error);
    DestroyWindow(g_app.hwnd);
    CoUninitialize();
    return 1;
  }
  boot_log(L"server已拉起");

  // 先建 WebView2 再等地址：环境初始化与子进程启动并行，缩短首屏时间。
  if (!init_webview()) {
    report_handoff_failure(L"WebView2 初始化失败");
    DestroyWindow(g_app.hwnd);
    CoUninitialize();
    return 1;
  }
  boot_log(L"WebView2初始化已发起");

  start_reader();
  // relayup 交接后的新壳：就绪后上报 ready；失败路径在上面各分支上报 failure。
  start_handoff_ready_watch();

  // 更新兜底：已到目标版本就静默清标记；仍停在旧版本则弹出“请手动安装”引导。
  xiaotu::shell::clear_update_handoff_if_applied(
      static_cast<int>(xiaotu::current_build_number()));
  PostMessageW(g_app.hwnd, kMsgUpdateGuide, guide_forced ? 1 : 0, 0);
  SetTimer(g_app.hwnd, kTimerStartup, g_startup_timeout_ms, nullptr);
  // 诊断开关：验证大文件 IO 期间 UI 消息泵是否仍在转，默认不写日志。
  if (getenv("XIAOTU_SHELL_UI_HEARTBEAT") != nullptr) {
    SetTimer(g_app.hwnd, kTimerUiHeartbeat, 250, nullptr);
  }

  // 启动自动更新桥：壳有自己的更新清单，与 server 的更新完全分开。
  // v2 清单 <product>/updates/<channel>/shell/manifest.json 只描述壳：
  //   artifacts.shell → relayup file 模式只换 xiaotu-shell.exe；
  //   artifacts.setup → 多文件 / 跨 DLL 版本走 Inno 安装包（壳内的既有通道）。
  // XIAOTU_UPDATE_URL 环境变量覆盖清单地址（本地端到端测试用）。
  std::string manifest_url = "https://dl.xiaotu.online/xiaotu/updates/stable/shell/manifest.json";
  if (const char* env = getenv("XIAOTU_UPDATE_URL"); env && *env) manifest_url = env;
  xiaotu::updater::UpdaterWin::instance().start(manifest_url, "stable");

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
