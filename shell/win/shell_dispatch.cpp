#include "shell_win_internal.h"

#include <oleauto.h>

namespace xiaotu::win {

HRESULT set_variant_bool(VARIANT* result, bool value) {
  if (!result) return S_OK;
  result->vt = VT_BOOL;
  result->boolVal = value ? VARIANT_TRUE : VARIANT_FALSE;
  return S_OK;
}

HRESULT set_variant_string(VARIANT* result, const std::string& text) {
  if (!result) return S_OK;
  // BSTR 是 UTF-16：直接塞 UTF-8 字节会把中文变乱码，必须先转换。
  const std::wstring wide = utf8_to_wide(text);
  result->vt = VT_BSTR;
  result->bstrVal = SysAllocString(wide.c_str());
  return result->bstrVal ? S_OK : E_OUTOFMEMORY;
}

BoundMethod::BoundMethod(IDispatch* target, DISPID dispid)
    : target_(target), dispid_(dispid) {
  target_->AddRef();
}

BoundMethod::~BoundMethod() { target_->Release(); }

HRESULT STDMETHODCALLTYPE BoundMethod::QueryInterface(REFIID riid, void** ppv) {
  if (!ppv) return E_POINTER;
  if (riid == IID_IUnknown || riid == IID_IDispatch) {
    *ppv = static_cast<IDispatch*>(this);
    AddRef();
    return S_OK;
  }
  *ppv = nullptr;
  return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE BoundMethod::AddRef() {
  return static_cast<ULONG>(InterlockedIncrement(&ref_));
}

ULONG STDMETHODCALLTYPE BoundMethod::Release() {
  const ULONG count = static_cast<ULONG>(InterlockedDecrement(&ref_));
  if (count == 0) delete this;
  return count;
}

HRESULT STDMETHODCALLTYPE BoundMethod::GetTypeInfoCount(UINT* count) {
  if (!count) return E_POINTER;
  *count = 0;
  return S_OK;
}

HRESULT STDMETHODCALLTYPE BoundMethod::GetTypeInfo(UINT, LCID, ITypeInfo**) {
  return E_NOTIMPL;
}

HRESULT STDMETHODCALLTYPE BoundMethod::GetIDsOfNames(REFIID, LPOLESTR* names, UINT count,
                                                     LCID, DISPID* ids) {
  // 运行时对函数对象用空名字解析，直接映射到默认成员。
  if (!count || !names || !ids) return S_OK;
  if (names[0] && names[0][0] == L'\0') {
    ids[0] = DISPID_VALUE;
    return S_OK;
  }
  return DISP_E_UNKNOWNNAME;
}

HRESULT STDMETHODCALLTYPE BoundMethod::Invoke(DISPID, REFIID riid, LCID lcid, WORD flags,
                                               DISPPARAMS* params, VARIANT* result,
                                               EXCEPINFO* exception, UINT* arg_error) {
  return target_->Invoke(dispid_, riid, lcid, flags, params, result, exception, arg_error);
}

HRESULT make_bound_method(IDispatch* target, DISPID dispid, VARIANT* result) {
  if (!result) return S_OK;
  result->vt = VT_DISPATCH;
  result->pdispVal = new BoundMethod(target, dispid);
  return S_OK;
}

}  // namespace xiaotu::win
