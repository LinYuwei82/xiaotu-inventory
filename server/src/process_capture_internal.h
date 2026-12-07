#pragma once

#include <atomic>
#include <cstddef>
#include <string>

#include "xiaotu/process_capture.h"

namespace xiaotu::process_detail {

// 平台进程启动与管道读取；实现分别位于 process_capture_win.cpp / posix.cpp。
ProcessResult run_platform_process(const std::string& program,
                                   const std::vector<std::string>& args,
                                   const std::atomic<bool>* cancel);

// Windows FormatMessage 清洗；POSIX 构建也保留该公共行为，供现有测试覆盖。
std::string clean_windows_error_message(const std::string& text);

std::string last_output_line(const std::string& output);
std::string compact_output(const std::string& output, std::size_t max_bytes);

}  // namespace xiaotu::process_detail
