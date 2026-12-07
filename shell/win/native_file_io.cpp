#include "native_file_io.h"

#include <windows.h>

#include <objbase.h>
#include <shobjidl.h>

#include <functional>

#include "shell_win_internal.h"

// OpenSSL base64 编解码 —— shell 已链接 OpenSSL::SSL OpenSSL::Crypto
#include <openssl/bio.h>
#include <openssl/buffer.h>
#include <openssl/evp.h>

namespace xiaotu::win {
namespace {

// 仅当本调用负责初始化 COM 时返回反初始化函数；S_FALSE 或
// RPC_E_CHANGED_MODE 表示当前线程已初始化，不能由这里 Uninitialize。
std::function<void()> initialize_com() {
  const HRESULT hr =
      CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  if (hr == S_OK) return [] { CoUninitialize(); };
  return nullptr;
}

bool item_path(IFileDialog* dialog, DialogResult* result) {
  IShellItem* item = nullptr;
  if (FAILED(dialog->GetResult(&item))) return false;
  PWSTR path = nullptr;
  bool ok = false;
  if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
    result->ok = true;
    result->path = path;
    CoTaskMemFree(path);
    ok = true;
  }
  item->Release();
  return ok;
}

bool is_base64_alphabet(unsigned char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
         (c >= '0' && c <= '9') || c == '+' || c == '/';
}

void set_decode_result(bool* ok, bool value) {
  if (ok) *ok = value;
}

size_t base64_padding(const std::string& encoded) {
  size_t padding = 0;
  while (padding < 2 && encoded.size() > padding &&
         encoded[encoded.size() - 1 - padding] == '=') {
    ++padding;
  }
  return padding;
}

}  // namespace

bool is_base64_text(const std::string& text) {
  if (text.empty()) return true;
  if (text.size() % 4 != 0) return false;
  size_t padding = 0;
  for (const unsigned char c : text) {
    if (c == '=') {
      ++padding;
      if (padding > 2) return false;
      continue;
    }
    if (!is_base64_alphabet(c) || padding > 0) return false;
  }
  return true;
}

std::vector<uint8_t> base64_decode(const std::string& encoded, bool* ok) {
  set_decode_result(ok, false);
  if (encoded.empty()) {
    set_decode_result(ok, true);
    return {};
  }
  if (!is_base64_text(encoded)) return {};
  std::vector<uint8_t> out((encoded.size() / 4) * 3);
  const int decoded =
      EVP_DecodeBlock(out.data(), reinterpret_cast<const unsigned char*>(encoded.data()),
                      static_cast<int>(encoded.size()));
  if (decoded < 0) return {};
  const size_t padding = base64_padding(encoded);
  if (static_cast<size_t>(decoded) < padding) return {};
  out.resize(static_cast<size_t>(decoded) - padding);
  set_decode_result(ok, true);
  return out;
}

std::string base64_encode(const uint8_t* data, size_t len) {
  if (!data || len == 0) return "";
  BIO* b64_bio = BIO_new(BIO_f_base64());
  BIO* mem = BIO_new(BIO_s_mem());
  if (!b64_bio || !mem) {
    BIO_free(b64_bio);
    BIO_free(mem);
    return "";
  }
  BIO_set_flags(b64_bio, BIO_FLAGS_BASE64_NO_NL);
  BIO* chain = BIO_push(b64_bio, mem);
  BIO_write(chain, data, static_cast<int>(len));
  BIO_flush(chain);
  BUF_MEM* buffer = nullptr;
  BIO_get_mem_ptr(chain, &buffer);
  std::string out(buffer->data, buffer->length);
  BIO_free_all(chain);
  return out;
}

DialogResult show_save_dialog(const std::wstring& default_name) {
  DialogResult result;
  auto uninitialize = initialize_com();

  IFileSaveDialog* dialog = nullptr;
  if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(&dialog)))) {
    if (uninitialize) uninitialize();
    return result;
  }
  if (!default_name.empty()) {
    dialog->SetFileName(default_name.c_str());
    // 用户如果把扩展名删掉，这里补默认扩展名，避免存出没有后缀的文件
    const auto dot = default_name.find_last_of(L'.');
    if (dot != std::wstring::npos && dot + 1 < default_name.size()) {
      dialog->SetDefaultExtension(default_name.substr(dot + 1).c_str());
    }
  }
  dialog->SetOptions(FOS_OVERWRITEPROMPT | FOS_FORCEFILESYSTEM);

  const HRESULT hr = dialog->Show(g_shell_hwnd);
  if (SUCCEEDED(hr)) item_path(dialog, &result);
  dialog->Release();
  if (uninitialize) uninitialize();
  return result;
}

void resolve_filter(std::wstring* name, std::wstring* spec) {
  if (!spec->empty()) return;
  const auto left = name->find(L'(');
  const auto right = left == std::wstring::npos ? std::wstring::npos
                                                : name->find(L')', left);
  if (left != std::wstring::npos && right != std::wstring::npos && right > left + 1) {
    *spec = name->substr(left + 1, right - left - 1);
    *name = name->substr(0, left);
    while (!name->empty() && (name->back() == L' ' || name->back() == L'\t')) {
      name->pop_back();
    }
  }
}

DialogResult show_open_dialog(const std::wstring& filter_name,
                              const std::wstring& filter_spec) {
  DialogResult result;
  std::wstring name = filter_name.empty() ? L"所有文件" : filter_name;
  std::wstring spec = filter_spec;
  resolve_filter(&name, &spec);
  if (spec.empty()) spec = L"*.*";

  auto uninitialize = initialize_com();
  IFileOpenDialog* dialog = nullptr;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(&dialog)))) {
    if (uninitialize) uninitialize();
    return result;
  }
  // pszName / pszSpec 指向的字符串必须在 Show() 之前保持有效，所以用局部变量持有
  COMDLG_FILTERSPEC filterspec{name.c_str(), spec.c_str()};
  dialog->SetFileTypes(1, &filterspec);
  dialog->SetFileTypeIndex(1);
  dialog->SetOptions(FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);

  const HRESULT hr = dialog->Show(g_shell_hwnd);
  if (SUCCEEDED(hr)) item_path(dialog, &result);
  dialog->Release();
  if (uninitialize) uninitialize();
  return result;
}

FileReadResult read_file_bytes(const std::wstring& path) {
  FileReadResult result;
  HANDLE handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) {
    result.error = FileReadError::read_failed;
    return result;
  }
  LARGE_INTEGER size{};
  if (!GetFileSizeEx(handle, &size)) {
    CloseHandle(handle);
    result.error = FileReadError::read_failed;
    return result;
  }
  if (size.QuadPart > 100LL * 1024 * 1024) {
    CloseHandle(handle);
    result.error = FileReadError::file_too_large;
    return result;
  }
  result.bytes.resize(static_cast<size_t>(size.QuadPart));
  if (size.QuadPart > 0) {
    DWORD read = 0;
    if (!ReadFile(handle, result.bytes.data(), static_cast<DWORD>(result.bytes.size()), &read,
                  nullptr) ||
        static_cast<LONGLONG>(read) != size.QuadPart) {
      CloseHandle(handle);
      result.bytes.clear();
      result.error = FileReadError::read_failed;
      return result;
    }
  }
  CloseHandle(handle);
  return result;
}

bool write_file_bytes(const std::wstring& path, const uint8_t* data, size_t len) {
  HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return false;
  DWORD written = 0;
  const bool ok = (len == 0) || WriteFile(handle, data, static_cast<DWORD>(len), &written, nullptr);
  CloseHandle(handle);
  return ok;
}

std::string normalize_resource_key(const std::wstring& path) {
  std::string key = wide_to_utf8(path);
  for (char& ch : key) {
    const unsigned char c = static_cast<unsigned char>(ch);
    if (c >= 'A' && c <= 'Z') ch = static_cast<char>(c - 'A' + 'a');
  }
  return key;
}

}  // namespace xiaotu::win
