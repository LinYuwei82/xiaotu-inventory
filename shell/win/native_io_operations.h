#pragma once

#include <string>

#include "shell_win_internal.h"

namespace xiaotu::win {

// 新异步 IPC：对话框在 UI 线程，文件操作投递到按路径串行的线程池。
// 返回值是 HostObject 同步返回的 bool；异步结果另经 kMsgNativeIoResult 回送。
bool submit_open_file(const std::shared_ptr<xiaotu::host::NativeIoRequest>& request,
                      const nlohmann::json& payload);
bool submit_save_file(const std::shared_ptr<xiaotu::host::NativeIoRequest>& request,
                      const nlohmann::json& payload);

// 旧版前端兼容入口：saveFile(filename, base64) / openFile(filterName, filterSpec)。
HRESULT legacy_save_file(const std::string& filename, const std::string& base64,
                         VARIANT* result);
HRESULT legacy_open_file(const std::string& filter_name, const std::string& filter_spec,
                         VARIANT* result);

}  // namespace xiaotu::win
