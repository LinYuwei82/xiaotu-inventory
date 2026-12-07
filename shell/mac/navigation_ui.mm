#import "navigation_ui.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

NSURL* XiaotuDefaultDownloadsURL(void) {
  NSURL* downloads = [[NSFileManager defaultManager] URLForDirectory:NSDownloadsDirectory
                                                            inDomain:NSUserDomainMask
                                                   appropriateForURL:nil
                                                              create:NO
                                                               error:NULL];
  if (downloads == nil) {
    downloads = [[NSFileManager defaultManager] URLForDirectory:NSDocumentDirectory
                                                       inDomain:NSUserDomainMask
                                              appropriateForURL:nil
                                                         create:NO
                                                          error:NULL];
  }
  return downloads;
}

BOOL XiaotuOpenExternalURL(NSString* url_text) {
  NSURL* url = [NSURL URLWithString:url_text];
  const BOOL http = [url.scheme isEqualToString:@"https"] || [url.scheme isEqualToString:@"http"];
  return url != nil && http && [[NSWorkspace sharedWorkspace] openURL:url];
}

// WKWebView 不会自己处理 <input type="file"> 的 click；必须由 UIDelegate
// 弹 NSOpenPanel，否则前端调用 fileInput.click() 完全没有反应。
// 主数据导入只接受服务端能解析的 .xlsx，这里也不放开其他类型。
@implementation XiaotuOpenPanelDelegate
- (void)webView:(WKWebView*)webView
    runOpenPanelWithParameters:(WKOpenPanelParameters*)parameters
             initiatedByFrame:(WKFrameInfo*)frame
            completionHandler:(void (^)(NSArray<NSURL*>* _Nullable URLs))completionHandler {
  (void)frame;
  NSOpenPanel* panel = [NSOpenPanel openPanel];
  panel.canChooseFiles = YES;
  panel.canChooseDirectories = NO;
  panel.allowsMultipleSelection = parameters.allowsMultipleSelection;
  UTType* xlsx = [UTType typeWithIdentifier:@"org.openxmlformats.spreadsheetml.sheet"];
  if (xlsx != nil) {
    panel.allowedContentTypes = @[ xlsx ];
  }
  panel.allowsOtherFileTypes = NO;
  NSURL* downloads = XiaotuDefaultDownloadsURL();
  if (downloads != nil) panel.directoryURL = downloads;
  void (^done)(NSModalResponse) = ^(NSModalResponse result) {
    if (result == NSModalResponseOK && panel.URLs.count > 0) {
      completionHandler(panel.URLs);
    } else {
      // 取消：把空结果交回 WebKit，前端不会触发 change，也就不会发导入请求。
      completionHandler(nil);
    }
  };
  if (webView.window != nil) {
    [panel beginSheetModalForWindow:webView.window completionHandler:done];
  } else {
    [panel beginWithCompletionHandler:done];
  }
}
@end

// 轻量握手阻断页：低于服务端最低支持版本时替换 WebView 内容，不进入业务界面。
// 页面内联样式，升级后可直接点「重新进入」再加载原地址。
static NSString* XiaotuEscapeHTML(NSString* text) {
  NSString* value = text ?: @"";
  value = [value stringByReplacingOccurrencesOfString:@"&" withString:@"&amp;"];
  value = [value stringByReplacingOccurrencesOfString:@"<" withString:@"&lt;"];
  value = [value stringByReplacingOccurrencesOfString:@">" withString:@"&gt;"];
  value = [value stringByReplacingOccurrencesOfString:@"\"" withString:@"&quot;"];
  return value;
}

NSString* XiaotuBlockingHTML(NSString* minimum, NSString* current, NSString* appURL) {
  NSString* minimumText = XiaotuEscapeHTML(minimum);
  NSString* currentText = XiaotuEscapeHTML(current);
  NSString* reloadURL = XiaotuEscapeHTML(appURL);
  return [NSString stringWithFormat:
      @"<!doctype html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\">"
       "<title>必须升级</title><style>"
       "html,body{height:100%%;margin:0}body{display:flex;align-items:center;"
       "justify-content:center;background:#f6f7f9;color:#1f2329;"
       "font:14px/1.7 -apple-system,BlinkMacSystemFont,'PingFang SC',sans-serif}"
       ".box{max-width:520px;padding:32px 36px;background:#fff;border:1px solid #e5e6eb;"
       "border-radius:12px;box-shadow:0 8px 24px rgba(31,35,41,.08)}"
       "h1{margin:0 0 12px;font-size:20px}"
       "p{margin:0 0 10px;color:#4e5969}"
       ".version{color:#1f2329;font-weight:600}"
       "a{display:inline-block;margin-top:12px;padding:8px 18px;border-radius:6px;"
       "background:#1664ff;color:#fff;text-decoration:none}"
       "</style></head><body><div class=\"box\">"
       "<h1>必须升级后才能继续使用</h1>"
       "<p>当前版本 <span class=\"version\">%@</span> 低于服务端要求的最低版本 "
       "<span class=\"version\">%@</span>。</p>"
       "<p>请退出本程序，安装新版本后重新打开。升级不会影响已有数据。</p>"
       "<a href=\"%@\">已升级，重新进入</a>"
       "</div></body></html>",
      currentText, minimumText, reloadURL];
}
