#include "shell_win_internal.h"

#include <shellapi.h>

#include <string>

#include "native_io_operations.h"

namespace xiaotu::win {
namespace {

PARAMDATA kOneVariantParam[] = {
    {const_cast<OLECHAR*>(L"arg0"), VT_VARIANT},
};
PARAMDATA kTwoVariantParams[] = {
    {const_cast<OLECHAR*>(L"arg0"), VT_VARIANT},
    {const_cast<OLECHAR*>(L"arg1"), VT_VARIANT},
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
    {const_cast<OLECHAR*>(L"saveFile"), kTwoVariantParams, 4, 3, CC_STDCALL, 2, DISPATCH_METHOD, VT_VARIANT},
    {const_cast<OLECHAR*>(L"openFile"), kTwoVariantParams, 5, 4, CC_STDCALL, 2, DISPATCH_METHOD, VT_VARIANT},
};

INTERFACEDATA kNativeIoInterface = {kNativeIoMethods, 5};

ITypeInfo* native_io_type_info() {
  static ITypeInfo* info = []() -> ITypeInfo* {
    ITypeInfo* created = nullptr;
    if (FAILED(CreateDispTypeInfo(&kNativeIoInterface, LOCALE_USER_DEFAULT, &created))) {
      return nullptr;
    }
    return created;
  }();
  return info;
}

class Arguments {
 public:
  Arguments(DISPPARAMS* params) : params_(params) {}

  // DISPPARAMS 参数倒序：rgvarg[0] 是最后一个参数。
  std::string string(int index) const {
    if (!params_ || index < 0 || static_cast<UINT>(index) >= params_->cArgs) return "";
    VARIANT* value = &params_->rgvarg[params_->cArgs - 1 - index];
    if (value->vt != VT_BSTR) return "";
    return wide_to_utf8(value->bstrVal ? value->bstrVal : L"");
  }

 private:
  DISPPARAMS* params_;
};

HRESULT open_url(const std::string& url, VARIANT* result) {
  if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0) {
    return set_variant_bool(result, false);
  }
  const HINSTANCE rc =
      ShellExecuteW(nullptr, L"open", utf8_to_wide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  return set_variant_bool(result, reinterpret_cast<INT_PTR>(rc) > 32);
}

HRESULT submit(const Arguments& args, VARIANT* result) {
  const std::string request_id = args.string(0);
  const std::string op = args.string(1);
  const std::string payload_text = args.string(2);
  auto request = native_io_registry().begin(request_id, op);
  if (!request) return set_variant_bool(result, false);  // 空 ID 或重复 ID：拒绝登记

  nlohmann::json payload = nlohmann::json::object();
  try {
    if (!payload_text.empty()) payload = nlohmann::json::parse(payload_text);
  } catch (const nlohmann::json::exception&) {
    finish_native_io_error(request, xiaotu::host::kNativeIoCodeInvalidRequest,
                           "请求参数不是合法 JSON");
    return set_variant_bool(result, false);
  }
  if (!payload.is_object()) payload = nlohmann::json::object();

  if (op == "openFile") return set_variant_bool(result, submit_open_file(request, payload));
  if (op == "saveFile") return set_variant_bool(result, submit_save_file(request, payload));
  finish_native_io_error(request, xiaotu::host::kNativeIoCodeUnknownOp,
                         "未知的 native_io 操作");
  return set_variant_bool(result, false);
}

}  // namespace

class NativeIoHost final : public IDispatch {
 public:
  NativeIoHost() = default;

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
    *count = native_io_type_info() ? 1 : 0;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT index, LCID, ITypeInfo** pp) override {
    if (!pp) return E_POINTER;
    if (index != 0) return DISP_E_BADINDEX;
    ITypeInfo* info = native_io_type_info();
    if (!info) return E_NOTIMPL;
    info->AddRef();
    *pp = info;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID, LPOLESTR* names, UINT count, LCID,
                                          DISPID* ids) override {
    static const wchar_t* kNames[] = {L"submit", L"cancel", L"openUrl", L"saveFile", L"openFile"};
    for (UINT i = 0; i < count; ++i) {
      ids[i] = DISPID_UNKNOWN;
      for (UINT j = 0; j < 5; ++j) {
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
    // 属性读取：返回绑定方法对象（见 BoundMethod 注释）
    if ((flags & DISPATCH_PROPERTYGET) &&
        !(flags & (DISPATCH_METHOD | DISPATCH_PROPERTYPUT))) {
      if (dispid >= 1 && dispid <= 5) return make_bound_method(this, dispid, result);
      return DISP_E_MEMBERNOTFOUND;
    }

    Arguments args(params);
    switch (dispid) {
      case 1:
        return submit(args, result);
      case 2:  // cancel(request_id) → bool
        return set_variant_bool(result, native_io_registry().cancel(args.string(0)));
      case 3:  // openUrl(url) → bool
        return open_url(args.string(0), result);
      case 4:  // 兼容旧前端：saveFile(filename, contentBase64) → bool
        return legacy_save_file(args.string(0), args.string(1), result);
      case 5:  // 兼容旧前端：openFile(filterName, filterSpec) → JSON
        return legacy_open_file(args.string(0), args.string(1), result);
      default:
        return DISP_E_MEMBERNOTFOUND;
    }
  }

 private:
  LONG ref_ = 1;
};

IDispatch* create_native_io_host() { return new NativeIoHost(); }

}  // namespace xiaotu::win
