#pragma once

#include <WebView2.h>

#include <string>

#include "nlohmann/json.hpp"

namespace xiaotu::win {

// 按前端 layout 创建打印设置；纸型非法时返回 nullptr 和稳定错误码。
ICoreWebView2PrintSettings* make_print_settings(ICoreWebView2Environment* env,
                                                const nlohmann::json& paper,
                                                std::string* failure_code);

// 处理 {kind:"printPdf", filename, paper}；所有结果经 UI WebMessage 回送。
void handle_print_pdf(ICoreWebView2* webview, ICoreWebView2Environment* env,
                      const nlohmann::json& message);

}  // namespace xiaotu::win
