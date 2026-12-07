#import "shell_window.h"

#include <cstdlib>

#import "app_lifecycle.h"
#import "app_menu.h"
#import "file_export.h"
#import "keychain_ipc.h"
#import "mac_native_io.h"
#import "navigation_ui.h"
#import "print_handler.h"
#import "update_bridge.h"

namespace xiaotu::platform::mac {
namespace {

// 窗口先行（方案：启动速度优化 P1-3）：窗口与 WebView 只建一次，
// show_splash 在 server 重初始化之前先建窗并显示 splash，run_webview 复用。
NSWindow* g_shell_window = nil;
WKWebView* g_shell_webview = nil;

struct ShellHandlers {
  XiaotuStateHandler* state = nil;
  XiaotuExportHandler* export_handler = nil;
  XiaotuPrintHandler* print = nil;
  XiaotuUpdateHandler* update = nil;
};

NSString* SplashHTML() {
  return @"<!doctype html><html><head><meta charset=\"utf-8\">"
         "<style>html,body{height:100%;margin:0;background:#f5f6f8;"
         "display:flex;align-items:center;justify-content:center;"
         "font-family:-apple-system,'PingFang SC',sans-serif;color:#64748b;"
         "font-size:15px}</style></head>"
         "<body><div>\u5c0f\u5154\u8fdb\u9500\u5b58 \u6b63\u5728\u542f\u52a8\u2026</div></body></html>";
}

XiaotuNativeIoHandler* InstallScriptHandlers(WKUserContentController* controller,
                                             ShellHandlers* handlers) {
  [controller addScriptMessageHandler:handlers->state name:@"xiaotuState"];
  [controller addScriptMessageHandler:handlers->export_handler name:@"xiaotuExport"];
  [controller addScriptMessageHandler:handlers->print name:@"xiaotuPrint"];
  [controller addScriptMessageHandler:handlers->print name:@"xiaotuPrintPdf"];
  for (NSString* name in @[
         @"xiaotuUpdateCheckNow", @"xiaotuUpdateStatus", @"xiaotuUpdateInstall",
         @"xiaotuUpdateOptions"
       ]) {
    [controller addScriptMessageHandler:handlers->update name:name];
  }
  static XiaotuKeychainHandler* keychain_handler = nil;
  if (keychain_handler == nil) keychain_handler = [[XiaotuKeychainHandler alloc] init];
  [controller addScriptMessageHandlerWithReply:keychain_handler
                                  contentWorld:[WKContentWorld pageWorld]
                                          name:@"xiaotuKeychain"];
  // native_io：请求经 WithReply 进入主线程，结果用 window.__xiaotuNativeIoResult 推回。
  static XiaotuNativeIoHandler* native_io_handler = nil;
  if (native_io_handler == nil) native_io_handler = [[XiaotuNativeIoHandler alloc] init];
  [controller addScriptMessageHandlerWithReply:native_io_handler
                                  contentWorld:[WKContentWorld pageWorld]
                                          name:@"native_io"];
  return native_io_handler;
}

WKWebView* CreateWebView(NSWindow* window, NSRect frame, ShellHandlers* handlers) {
  WKWebViewConfiguration* configuration = [[WKWebViewConfiguration alloc] init];
  WKUserContentController* controller = [[WKUserContentController alloc] init];
  XiaotuNativeIoHandler* native_io_handler = InstallScriptHandlers(controller, handlers);
  native_io_handler.window = window;
  configuration.userContentController = controller;
  WKWebView* webview = [[WKWebView alloc] initWithFrame:frame configuration:configuration];
  // UIDelegate 是 weak，静态变量负责持有；没有它，导入按钮的 fileInput.click() 不会弹面板。
  static XiaotuOpenPanelDelegate* open_panel_delegate = nil;
  if (open_panel_delegate == nil) open_panel_delegate = [[XiaotuOpenPanelDelegate alloc] init];
  [webview setUIDelegate:open_panel_delegate];
  [webview setAutoresizingMask:(NSViewWidthSizable | NSViewHeightSizable)];
  [window setContentView:webview];
  handlers->print.webview = webview;
  handlers->print.window = window;
  handlers->export_handler.window = window;
  handlers->update.webview = webview;
  native_io_handler.webview = webview;
  return webview;
}

void InstallUIHeartbeat() {
  // 诊断开关：验证大文件 IO 期间主线程 run loop 是否仍在转。
  if (getenv("XIAOTU_SHELL_UI_HEARTBEAT") == nullptr) return;
  static NSTimer* heartbeat = nil;
  if (heartbeat != nil) return;
  heartbeat = [NSTimer scheduledTimerWithTimeInterval:0.25
                                              repeats:YES
                                                block:^(NSTimer* timer) {
                                                  (void)timer;
                                                  static unsigned long long seq = 0;
                                                  NSLog(@"[xiaotu] UI心跳 seq=%llu", ++seq);
                                                }];
}

}  // namespace

void ensure_shell_window(const std::string& title) {
  if (g_shell_window != nil) return;
  [NSApplication sharedApplication];
  [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
  XiaotuAppDelegate* delegate = [[XiaotuAppDelegate alloc] init];
  [NSApp setDelegate:delegate];

  NSString* app_name = [NSString stringWithUTF8String:title.c_str()];
  static ShellHandlers handlers;
  handlers.state = [[XiaotuStateHandler alloc] init];
  handlers.export_handler = [[XiaotuExportHandler alloc] init];
  handlers.print = [[XiaotuPrintHandler alloc] init];
  handlers.update = [[XiaotuUpdateHandler alloc] init];
  XiaotuInstallMainMenu(app_name, handlers.print);

  const NSRect frame = NSMakeRect(0, 0, 1280, 840);
  NSWindow* window = [[NSWindow alloc]
      initWithContentRect:frame
                styleMask:(NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                           NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable)
                  backing:NSBackingStoreBuffered
                    defer:NO];
  [window setTitle:app_name];
  [window setMinSize:NSMakeSize(960, 600)];
  // 窗口本体也涂 splash 底色：WebKit 首帧落地前不闪白。
  [window setBackgroundColor:[NSColor colorWithSRGBRed:0xf5 / 255.0 green:0xf6 / 255.0
                                                 blue:0xf8 / 255.0 alpha:1.0]];
  // NSWindow.delegate 是 weak，必须自己持有；窗口关闭前由它决定放行还是弹确认。
  static XiaotuWindowDelegate* window_delegate = nil;
  if (window_delegate == nil) window_delegate = [[XiaotuWindowDelegate alloc] init];
  [window setDelegate:window_delegate];

  WKWebView* webview = CreateWebView(window, frame, &handlers);
  XiaotuNativeIoSetActiveWebView(webview);
  [window center];
  g_shell_window = window;
  g_shell_webview = webview;
  InstallUIHeartbeat();
}

NSWindow* shell_window() { return g_shell_window; }
WKWebView* shell_webview() { return g_shell_webview; }

}  // namespace xiaotu::platform::mac

namespace xiaotu::platform {

void show_splash(const std::string& title) {
  @autoreleasepool {
    mac::ensure_shell_window(title);
    [mac::shell_webview() loadHTMLString:mac::SplashHTML() baseURL:nil];
    [mac::shell_window() makeKeyAndOrderFront:nil];
    NSLog(@"[xiaotu] 启动打点 splash已显示");
    // 泵事件循环至多 150ms 让 WebKit 把 splash 首帧画出来；之后主线程继续跑重活。
    const NSTimeInterval deadline = [NSDate timeIntervalSinceReferenceDate] + 0.15;
    while ([NSDate timeIntervalSinceReferenceDate] < deadline) {
      [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode
                               beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
    }
  }
}

}  // namespace xiaotu::platform
