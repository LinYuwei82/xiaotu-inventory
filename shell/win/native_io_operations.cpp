#include "native_io_operations.h"

#include <chrono>
#include <string>
#include <utility>
#include <vector>

#include "native_file_io.h"

namespace xiaotu::win {
namespace {

using Request = std::shared_ptr<xiaotu::host::NativeIoRequest>;

std::wstring filename_of(const std::wstring& path) {
  std::wstring filename = path;
  const auto slash = filename.find_last_of(L"\\/");
  if (slash != std::wstring::npos) filename = filename.substr(slash + 1);
  return filename;
}

double elapsed(std::chrono::steady_clock::time_point from,
               std::chrono::steady_clock::time_point to) {
  return std::chrono::duration<double, std::milli>(to - from).count();
}

bool request_live_or_finish(const Request& request) {
  if (native_io_registry().is_live(request->id)) return true;
  native_io_registry().finish(request->id);
  return false;
}

void finish_read_success(const Request& request, const std::wstring& path,
                        const FileReadResult& read,
                        std::chrono::steady_clock::time_point queued_at,
                        std::chrono::steady_clock::time_point started_at) {
  nlohmann::json out = {
      {"name", wide_to_utf8(filename_of(path))},
      {"base64", base64_encode(read.bytes.data(), read.bytes.size())},
      {"size", read.bytes.size()},
  };
  finish_native_io(request, xiaotu::host::kNativeIoStatusOk, xiaotu::host::kNativeIoCodeOk,
                   "", std::move(out), elapsed(queued_at, started_at),
                   elapsed(started_at, std::chrono::steady_clock::now()));
}

}  // namespace

bool submit_open_file(const Request& request, const nlohmann::json& payload) {
  const std::string filter_name = payload.value("filter_name", std::string());
  const std::string filter_spec = payload.value("filter_spec", std::string());
  // 模态对话框留在 UI 线程；选完文件后立刻返回，读文件进线程池。
  const DialogResult dialog =
      show_open_dialog(utf8_to_wide(filter_name), utf8_to_wide(filter_spec));
  if (!dialog.ok) {
    finish_native_io_cancel(request);
    return true;
  }
  const std::wstring path = dialog.path;
  const std::string key = normalize_resource_key(path);
  const auto queued_at = std::chrono::steady_clock::now();
  native_io_runner().post(key, [request, path, queued_at] {
    if (!request_live_or_finish(request)) return;
    const auto started_at = std::chrono::steady_clock::now();
    const FileReadResult read = read_file_bytes(path);
    if (read.error == FileReadError::file_too_large) {
      finish_native_io_error(request, xiaotu::host::kNativeIoCodeFileTooLarge,
                             "文件超过 100MB 上限");
      return;
    }
    if (read.error != FileReadError::none) {
      finish_native_io_error(request, xiaotu::host::kNativeIoCodeReadFailed, "读取文件失败");
      return;
    }
    finish_read_success(request, path, read, queued_at, started_at);
  });
  return true;
}

bool submit_save_file(const Request& request, const nlohmann::json& payload) {
  const std::string filename = payload.value("filename", std::string());
  const std::string base64 = payload.value("base64", std::string());
  if (filename.empty()) {
    finish_native_io_error(request, xiaotu::host::kNativeIoCodeInvalidRequest, "缺少文件名");
    return false;
  }
  // 对话框只用到文件名；base64 解码与写盘都在线程池里做。
  const DialogResult dialog = show_save_dialog(utf8_to_wide(filename));
  if (!dialog.ok) {
    finish_native_io_cancel(request);
    return true;
  }
  const std::wstring path = dialog.path;
  const std::string key = normalize_resource_key(path);
  const auto queued_at = std::chrono::steady_clock::now();
  native_io_runner().post(key, [request, path, base64, queued_at] {
    if (!request_live_or_finish(request)) return;
    const auto started_at = std::chrono::steady_clock::now();
    bool decode_ok = false;
    std::vector<uint8_t> bytes = base64_decode(base64, &decode_ok);
    if (!decode_ok) {
      finish_native_io_error(request, xiaotu::host::kNativeIoCodeDecodeFailed,
                             "导出内容不是合法的 base64");
      return;
    }
    if (!write_file_bytes(path, bytes.data(), bytes.size())) {
      finish_native_io_error(request, xiaotu::host::kNativeIoCodeWriteFailed, "写入文件失败");
      return;
    }
    nlohmann::json out = {{"bytes", bytes.size()}};
    finish_native_io(request, xiaotu::host::kNativeIoStatusOk, xiaotu::host::kNativeIoCodeOk,
                     "", std::move(out), elapsed(queued_at, started_at),
                     elapsed(started_at, std::chrono::steady_clock::now()));
  });
  return true;
}

HRESULT legacy_save_file(const std::string& filename, const std::string& base64,
                         VARIANT* result) {
  const std::wstring name = utf8_to_wide(filename);
  bool decode_ok = false;
  std::vector<uint8_t> bytes = base64_decode(base64, &decode_ok);
  if (!base64.empty() && !decode_ok) return set_variant_bool(result, false);
  if (name.empty()) return set_variant_bool(result, false);
  const DialogResult dialog = show_save_dialog(name);
  if (!dialog.ok) return set_variant_bool(result, false);
  return set_variant_bool(result, write_file_bytes(dialog.path, bytes.data(), bytes.size()));
}

HRESULT legacy_open_file(const std::string& filter_name, const std::string& filter_spec,
                         VARIANT* result) {
  const DialogResult dialog =
      show_open_dialog(utf8_to_wide(filter_name), utf8_to_wide(filter_spec));
  if (!dialog.ok) return set_variant_string(result, "{\"ok\":false}");
  const FileReadResult read = read_file_bytes(dialog.path);
  if (read.error != FileReadError::none) {
    return set_variant_string(result, "{\"ok\":false,\"error\":\"read_failed\"}");
  }
  const nlohmann::json j = {
      {"ok", true},
      {"name", wide_to_utf8(filename_of(dialog.path))},
      {"base64", base64_encode(read.bytes.data(), read.bytes.size())},
      {"size", read.bytes.size()},
  };
  return set_variant_string(result, j.dump());
}

}  // namespace xiaotu::win
