#pragma once

#import <Cocoa/Cocoa.h>
#import <WebKit/WebKit.h>

#include <string>

namespace xiaotu::platform::mac {

// 窗口由 shell_window.mm 持有，show_splash 与 run_webview 共用同一实例。
void ensure_shell_window(const std::string& title);
NSWindow* shell_window();
WKWebView* shell_webview();

}  // namespace xiaotu::platform::mac
