#include "shell_win_internal.h"

#include <oleauto.h>

#include <string>

#include "host_contract.h"
#include "shell_log.h"
#include "update_guard.h"
#include "xiaotu/log.h"

namespace xiaotu::win {
namespace {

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
  static ITypeInfo* info = []() -> ITypeInfo* {
    ITypeInfo* created = nullptr;
    if (FAILED(CreateDispTypeInfo(&kUpdaterInterface, LOCALE_USER_DEFAULT, &created))) {
      return nullptr;
    }
    return created;
  }();
  return info;
}

HRESULT report_startup(VARIANT* result) {
  auto& updater = xiaotu::updater::UpdaterWin::instance();
  nlohmann::json message;
  message["event"] = "startup";
  try {
    message["status"] = nlohmann::json::parse(updater.statusJson());
  } catch (const nlohmann::json::exception&) {
    message["status"] = nlohmann::json::object();
  }
  try {
    message["install_result"] = nlohmann::json::parse(updater.installResultJson());
  } catch (const nlohmann::json::exception&) {
  }
  post_web_message_json(
      message.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
  return set_variant_string(result, "");
}

void complete_install(const std::string& code, const std::string& detail) {
  const auto base = BindCompletion("installUpdate");
  base(code, detail);
  // mote 模式：STARTED=setup 已启动（Inno /RELAUNCH=1 负责替换与重启），
  // 壳必须退出，否则运行中的 exe 被占用，覆盖不了。WM_CLOSE → shutdown_child
  // 经 Job Object 带走 server 进程树。
  // MANUAL=绿色版只打开了 zip 目录：这里不能再关窗，否则用户什么都还没看到
  // 就「闪退」了；留在界面上按提示手动关闭并解压覆盖。
  if (code != xiaotu::host::kCodeStarted || !g_shell_hwnd) return;

  // relayup 在替换后自己拉起新壳；若它拉不起来（例如非 ASCII
  // 安装路径），窗口会消失且无人重启。这里额外拉一个独立看门狗，
  // 超时仍没有壳进程时用本机 exe 重新打开并提示手动安装。
  std::wstring watchdog_error;
  if (!xiaotu::shell::start_update_watchdog(GetCurrentProcessId(), &watchdog_error)) {
    xiaotu::log_warn("更新看门狗：启动失败 " + wide_to_utf8(watchdog_error));
  }
  PostMessageW(g_shell_hwnd, WM_CLOSE, 0, 0);
}

}  // namespace

class UpdaterHost final : public IDispatch {
 public:
  UpdaterHost() = default;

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
    const ULONG count = static_cast<ULONG>(InterlockedDecrement(&ref_));
    if (count == 0) delete this;
    return count;
  }
  HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT* count) override {
    if (!count) return E_POINTER;
    *count = updater_type_info() ? 1 : 0;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT index, LCID, ITypeInfo** pp) override {
    if (!pp) return E_POINTER;
    if (index != 0) return DISP_E_BADINDEX;
    ITypeInfo* info = updater_type_info();
    if (!info) return E_NOTIMPL;
    info->AddRef();
    *pp = info;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID, LPOLESTR* names, UINT count, LCID,
                                          DISPID* ids) override {
    static const wchar_t* kNames[] = {
        L"checkNow", L"downloadUpdate", L"installUpdate",
        L"cancelPrefetch", L"setOptions", L"statusJson",
        L"checkMinSupportedVersion", L"installResult",
        L"ackInstallResult", L"reportStartup",
    };
    for (UINT i = 0; i < count; ++i) {
      ids[i] = DISPID_UNKNOWN;
      for (UINT j = 0; j < 10; ++j) {
        if (wcscmp(names[i], kNames[j]) == 0) {
          ids[i] = static_cast<DISPID>(j + 1);
          break;
        }
      }
      if (ids[i] == DISPID_UNKNOWN) return DISP_E_UNKNOWNNAME;
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE Invoke(DISPID dispid, REFIID, LCID, WORD flags,
                                   DISPPARAMS* params, VARIANT* result,
                                   EXCEPINFO*, UINT*) override {
    // 属性读取：运行时用 get 探测成员，返回绑定方法对象，JS 才能 obj.method(...)
    if ((flags & DISPATCH_PROPERTYGET) &&
        !(flags & (DISPATCH_METHOD | DISPATCH_PROPERTYPUT))) {
      if (dispid >= 1 && dispid <= 10) return make_bound_method(this, dispid, result);
      return DISP_E_MEMBERNOTFOUND;
    }
    return invoke_method(dispid, params, result);
  }

 private:
  HRESULT invoke_method(DISPID dispid, DISPPARAMS* params, VARIANT* result) {
    auto& updater = xiaotu::updater::UpdaterWin::instance();
    switch (dispid) {
      case 1:
        updater.checkNow(BindCompletion("checkNow"));
        return set_variant_string(result, "");
      case 2:
        updater.downloadUpdate(BindCompletion("downloadUpdate"));
        return set_variant_string(result, "");
      case 3:
        updater.installUpdate(complete_install);
        return set_variant_string(result, "");
      case 4:
        updater.cancelPrefetch(BindCompletion("cancelPrefetch"));
        return set_variant_string(result, "");
      case 5:
        return set_options(updater, params, result);
      case 6:
        return set_variant_string(result, updater.statusJson());
      case 7:
        updater.checkMinSupportedVersion(BindCompletion("checkMinSupportedVersion"));
        return set_variant_string(result, "");
      case 8:
        return set_variant_string(result, updater.installResultJson());
      case 9:
        updater.ackInstallResult();
        return set_variant_string(result, "");
      case 10:
        return report_startup(result);
      default:
        return DISP_E_MEMBERNOTFOUND;
    }
  }

  static HRESULT set_options(xiaotu::updater::UpdaterWin& updater, DISPPARAMS* params,
                             VARIANT* result) {
    if (!params || params->cArgs < 2) return E_INVALIDARG;
    const bool auto_check =
        (params->rgvarg[params->cArgs - 2].vt == VT_BOOL) &&
        (params->rgvarg[params->cArgs - 2].boolVal != VARIANT_FALSE);
    const bool prefetch =
        (params->rgvarg[params->cArgs - 1].vt == VT_BOOL) &&
        (params->rgvarg[params->cArgs - 1].boolVal != VARIANT_FALSE);
    updater.setOptions(auto_check, prefetch, BindCompletion("setOptions"));
    return set_variant_string(result, "");
  }

  LONG ref_ = 1;
};

IDispatch* create_updater_host() { return new UpdaterHost(); }

}  // namespace xiaotu::win
