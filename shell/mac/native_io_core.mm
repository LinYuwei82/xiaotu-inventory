#import "native_io_internal.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import "navigation_ui.h"

void XiaotuConfigureOpenPanel(NSOpenPanel* panel, NSDictionary* payload) {
  NSString* filter_name =
      [payload[@"filter_name"] isKindOfClass:[NSString class]] ? payload[@"filter_name"] : @"";
  NSString* filter_spec =
      [payload[@"filter_spec"] isKindOfClass:[NSString class]] ? payload[@"filter_spec"] : @"";
  const BOOL xlsx_only = [filter_spec.lowercaseString containsString:@"xlsx"] ||
                         [filter_name.lowercaseString containsString:@"excel"];
  panel.canChooseFiles = YES;
  panel.canChooseDirectories = NO;
  panel.allowsMultipleSelection = NO;
  panel.allowsOtherFileTypes = !xlsx_only;
  if (xlsx_only) {
    UTType* xlsx = [UTType typeWithIdentifier:@"org.openxmlformats.spreadsheetml.sheet"];
    if (xlsx != nil) panel.allowedContentTypes = @[ xlsx ];
  }
  panel.directoryURL = XiaotuDefaultDownloadsURL();
}

// 请求经 addScriptMessageHandlerWithReply 进入主线程；模态 NSOpen/SavePanel 也在
// 主线程弹；整文件读写与 base64 编解码进固定线程池，结果统一回到主线程调用
// window.__xiaotuNativeIoResult(frame)。request_id 由前端生成并在结果帧原样带回。

static __weak WKWebView* g_native_io_webview = nil;
static NSMutableDictionary<NSString*, NSSavePanel*>* g_native_io_panels = nil;

void XiaotuNativeIoSetActiveWebView(WKWebView* webview) {
  g_native_io_webview = webview;
}

void XiaotuNativeIoWindowWillClose(void) {
  XiaotuNativeIoRegistry().clear();
  g_native_io_webview = nil;
}

xiaotu::host::NativeIoRequestRegistry& XiaotuNativeIoRegistry() {
  static xiaotu::host::NativeIoRequestRegistry registry;
  return registry;
}

xiaotu::host::SerialTaskRunner& XiaotuNativeIoRunner() {
  static xiaotu::host::SerialTaskRunner runner(2);
  return runner;
}

std::string XiaotuStdString(NSString* text) {
  if (text == nil) return {};
  const char* utf8 = text.UTF8String;
  return utf8 == nullptr ? std::string() : std::string(utf8);
}

NSString* XiaotuNativeCode(const char* code) {
  return [NSString stringWithUTF8String:code];
}

double XiaotuElapsedMs(std::chrono::steady_clock::time_point from,
                       std::chrono::steady_clock::time_point to) {
  return std::chrono::duration<double, std::milli>(to - from).count();
}

NSDictionary* XiaotuNativeIoFrame(NSString* request_id, NSString* op, NSString* status,
                                  NSString* code, NSString* message, NSDictionary* payload,
                                  double queue_ms, double io_ms) {
  NSMutableDictionary* frame = [@{
    @"event" : [NSString stringWithUTF8String:xiaotu::host::kNativeIoEvent],
    @"request_id" : request_id ?: @"",
    @"op" : op ?: @"",
    @"status" : status,
    @"code" : code,
    @"timing" : @{@"queue_ms" : @(queue_ms), @"io_ms" : @(io_ms)},
  } mutableCopy];
  if (message.length > 0) frame[@"message"] = message;
  if (payload != nil) frame[@"payload"] = payload;
  return frame;
}

// 序列化在 worker 上完成；主线程只做 evaluateJavaScript。
static void XiaotuPostNativeIoFrame(NSDictionary* frame) {
  NSData* data = [NSJSONSerialization dataWithJSONObject:frame options:0 error:nil];
  if (data == nil) return;
  NSString* json = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
  if (json == nil) return;
  dispatch_async(dispatch_get_main_queue(), ^{
    WKWebView* webview = g_native_io_webview;
    if (webview == nil) return;
    NSString* script = [NSString
        stringWithFormat:@"window.__xiaotuNativeIoResult && window.__xiaotuNativeIoResult(%@);",
                         json];
    [webview evaluateJavaScript:script completionHandler:nil];
  });
}

// finish() 同时判定「取消 / 完成」；返回空表示请求已作废，结果必须丢弃。
void XiaotuFinishNativeIo(NSString* request_id, NSDictionary* frame) {
  if (!XiaotuNativeIoRegistry().finish(XiaotuStdString(request_id))) return;
  XiaotuPostNativeIoFrame(frame);
}

void XiaotuNativeIoFail(NSString* request_id, NSString* op, NSString* code,
                        NSString* message) {
  XiaotuFinishNativeIo(
      request_id,
      XiaotuNativeIoFrame(request_id, op, XiaotuNativeCode(xiaotu::host::kNativeIoStatusError),
                          code, message, nil, 0, 0));
}

void XiaotuNativeIoFinishCanceled(NSString* request_id, NSString* op) {
  XiaotuFinishNativeIo(
      request_id,
      XiaotuNativeIoFrame(request_id, op,
                          XiaotuNativeCode(xiaotu::host::kNativeIoStatusCanceled),
                          XiaotuNativeCode(xiaotu::host::kNativeIoCodeUserCancel), nil, nil, 0,
                          0));
}

void XiaotuNativeIoFinishTimed(NSString* request_id, NSString* op, NSString* status,
                               NSString* code, NSString* message, NSDictionary* payload,
                               std::chrono::steady_clock::time_point queued_at,
                               std::chrono::steady_clock::time_point started_at) {
  const auto finished_at = std::chrono::steady_clock::now();
  XiaotuFinishNativeIo(
      request_id,
      XiaotuNativeIoFrame(request_id, op, status, code, message, payload,
                          XiaotuElapsedMs(queued_at, started_at),
                          XiaotuElapsedMs(started_at, finished_at)));
}

bool XiaotuNativeIoClaimWorker(NSString* request_id) {
  if (XiaotuNativeIoRegistry().is_live(XiaotuStdString(request_id))) return true;
  XiaotuNativeIoRegistry().finish(XiaotuStdString(request_id));
  return false;
}

void XiaotuNativeIoTrackPanel(NSSavePanel* panel, NSString* request_id) {
  if (g_native_io_panels == nil) g_native_io_panels = [NSMutableDictionary dictionary];
  g_native_io_panels[request_id] = panel;
}

void XiaotuNativeIoUntrackPanel(NSString* request_id) {
  [g_native_io_panels removeObjectForKey:request_id];
}

void XiaotuNativeIoCancelPanel(NSString* request_id) {
  NSSavePanel* panel = g_native_io_panels[request_id];
  if (panel == nil) return;
  [g_native_io_panels removeObjectForKey:request_id];
  [panel cancel:nil];
}

void XiaotuPresentModalPanel(NSSavePanel* panel, NSWindow* window,
                             void (^completion)(NSModalResponse result)) {
  if (window != nil) {
    [panel beginSheetModalForWindow:window completionHandler:completion];
  } else {
    [panel beginWithCompletionHandler:completion];
  }
}
