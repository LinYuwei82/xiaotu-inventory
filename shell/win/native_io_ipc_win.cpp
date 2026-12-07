#include "shell_win_internal.h"

#include <utility>

namespace xiaotu::win {
namespace {

double elapsed_ms(std::chrono::steady_clock::time_point from,
                  std::chrono::steady_clock::time_point to) {
  return std::chrono::duration<double, std::milli>(to - from).count();
}

nlohmann::json native_io_frame(const xiaotu::host::NativeIoRequest& request,
                               const char* status, const char* code,
                               const std::string& message, nlohmann::json payload,
                               double queue_ms, double io_ms) {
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

}  // namespace

xiaotu::host::NativeIoRequestRegistry& native_io_registry() {
  static xiaotu::host::NativeIoRequestRegistry registry;
  return registry;
}

xiaotu::host::SerialTaskRunner& native_io_runner() {
  static xiaotu::host::SerialTaskRunner runner(2);
  return runner;
}

void post_native_io_json(const std::string& json) {
  auto* payload = new NativeIoResultPayload{utf8_to_wide(json)};
  if (!g_shell_hwnd ||
      !PostMessageW(g_shell_hwnd.load(), kMsgNativeIoResult, 0,
                    reinterpret_cast<LPARAM>(payload))) {
    delete payload;
  }
}

void finish_native_io(const std::shared_ptr<xiaotu::host::NativeIoRequest>& request,
                      const char* status, const char* code, const std::string& message,
                      nlohmann::json payload, double queue_ms, double io_ms) {
  // finish() 内部做「取消 / 完成」的原子判定；返回 nullptr 时结果必须丢弃。
  if (!native_io_registry().finish(request->id)) return;
  post_native_io_json(native_io_frame(*request, status, code, message, std::move(payload),
                                      queue_ms, io_ms)
                          .dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
}

void finish_native_io_error(
    const std::shared_ptr<xiaotu::host::NativeIoRequest>& request, const char* code,
    const std::string& message) {
  finish_native_io(request, xiaotu::host::kNativeIoStatusError, code, message);
}

void finish_native_io_cancel(
    const std::shared_ptr<xiaotu::host::NativeIoRequest>& request) {
  finish_native_io(request, xiaotu::host::kNativeIoStatusCanceled,
                   xiaotu::host::kNativeIoCodeUserCancel);
}

double native_io_elapsed_ms(std::chrono::steady_clock::time_point from,
                            std::chrono::steady_clock::time_point to) {
  return elapsed_ms(from, to);
}

}  // namespace xiaotu::win
