#import <Cocoa/Cocoa.h>
#import <WebKit/WebKit.h>

#include <string>

#import "shell_window.h"
#import "update_startup.h"
#include "webview.h"

namespace xiaotu::platform {

int run_webview(const std::string& url, const std::string& title) {
  // 启动耗时打点（方案：启动速度优化 P0-1）：server 侧阶段在 cli_main 落日志，
  // 这里补壳侧三点；NSLog 走统一日志，不新增文件。
  NSLog(@"[xiaotu] 启动打点 run_webview进入");
  @autoreleasepool {
    mac::ensure_shell_window(title);
    if (mac::shell_window().isVisible) {
      NSLog(@"[xiaotu] 启动打点 窗口已显示");
    } else {
      [mac::shell_window() makeKeyAndOrderFront:nil];
      NSLog(@"[xiaotu] 启动打点 窗口已显示");
    }

    NSURL* nsurl = [NSURL URLWithString:[NSString stringWithUTF8String:url.c_str()]];
    [mac::shell_webview() loadRequest:[NSURLRequest requestWithURL:nsurl]];
    NSLog(@"[xiaotu] 启动打点 开始加载页面");
    XiaotuStartUpdateServices(nsurl);
    XiaotuCheckMinimumSupportedVersion([NSString stringWithUTF8String:url.c_str()]);

    [NSApp activateIgnoringOtherApps:YES];
    [NSApp run];
  }
  return 0;
}

}  // namespace xiaotu::platform
