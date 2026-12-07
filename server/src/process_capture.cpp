#include "xiaotu/process_capture.h"

#include <cstddef>
#include <string>

#include "process_capture_internal.h"

namespace xiaotu {

std::string process_failure_text(const ProcessResult& result) {
  if (!result.started) {
    return result.error.empty() ? "程序未能启动" : result.error;
  }
  return "进程已启动，但无法获取退出状态：" +
         (result.error.empty() ? std::string("原因未知") : result.error);
}

std::string last_output_line(const std::string& output) {
  return process_detail::last_output_line(output);
}

std::string compact_output(const std::string& output, std::size_t max_bytes) {
  return process_detail::compact_output(output, max_bytes);
}

std::string clean_windows_error_message(const std::string& text) {
  return process_detail::clean_windows_error_message(text);
}

ProcessResult run_process_capture(const std::string& program,
                                  const std::vector<std::string>& args,
                                  const std::atomic<bool>* cancel) {
  if (program.empty()) {
    ProcessResult result;
    result.error = "程序路径为空";
    return result;
  }
  if (cancel != nullptr && cancel->load()) {
    ProcessResult result;
    result.canceled = true;
    result.error = "已取消";
    return result;
  }
  return process_detail::run_platform_process(program, args, cancel);
}

}  // namespace xiaotu
