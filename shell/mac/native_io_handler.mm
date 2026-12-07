#import "native_io_internal.h"

#import "navigation_ui.h"

@implementation XiaotuNativeIoHandler

- (void)userContentController:(WKUserContentController*)controller
      didReceiveScriptMessage:(WKScriptMessage*)message
                 replyHandler:(void (^)(id _Nullable, NSString* _Nullable))replyHandler {
  (void)controller;
  NSDictionary* body = [message.body isKindOfClass:[NSDictionary class]] ? message.body : @{};
  NSString* kind = [body[@"kind"] isKindOfClass:[NSString class]] ? body[@"kind"] : @"request";
  if ([kind isEqualToString:@"cancel"]) {
    [self cancelRequest:body replyHandler:replyHandler];
    return;
  }
  if ([kind isEqualToString:@"openUrl"]) {
    NSString* url_text = [body[@"url"] isKindOfClass:[NSString class]] ? body[@"url"] : @"";
    replyHandler(@{@"ok" : @(XiaotuOpenExternalURL(url_text))}, nil);
    return;
  }
  [self dispatchRequest:body replyHandler:replyHandler];
}

- (void)cancelRequest:(NSDictionary*)body
         replyHandler:(void (^)(id _Nullable, NSString* _Nullable))replyHandler {
  NSString* request_id =
      [body[@"request_id"] isKindOfClass:[NSString class]] ? body[@"request_id"] : @"";
  XiaotuNativeIoRegistry().cancel(XiaotuStdString(request_id));
  // 对话框还开着时直接取消面板；工作线程中的请求只标记作废。
  XiaotuNativeIoCancelPanel(request_id);
  replyHandler(@{@"ok" : @YES}, nil);
}

- (void)dispatchRequest:(NSDictionary*)body
           replyHandler:(void (^)(id _Nullable, NSString* _Nullable))replyHandler {
  NSString* request_id =
      [body[@"request_id"] isKindOfClass:[NSString class]] ? body[@"request_id"] : @"";
  NSString* op = [body[@"op"] isKindOfClass:[NSString class]] ? body[@"op"] : @"";
  NSDictionary* payload =
      [body[@"payload"] isKindOfClass:[NSDictionary class]] ? body[@"payload"] : @{};
  if (request_id.length == 0 || op.length == 0) {
    replyHandler(@{@"ok" : @NO, @"error" : @"invalid_request"}, nil);
    return;
  }
  auto request = XiaotuNativeIoRegistry().begin(XiaotuStdString(request_id), XiaotuStdString(op));
  if (!request) {
    replyHandler(@{@"ok" : @NO, @"error" : @"duplicate_request"}, nil);
    return;
  }
  // 先确认接收，结果稍后通过 __xiaotuNativeIoResult 推回。
  replyHandler(@{@"ok" : @YES}, nil);
  [self performOperation:op requestID:request_id payload:payload];
}

- (void)performOperation:(NSString*)op
               requestID:(NSString*)request_id
                 payload:(NSDictionary*)payload {
  if ([op isEqualToString:@"openFile"]) {
    [self submitOpenFile:request_id payload:payload];
  } else if ([op isEqualToString:@"saveFile"]) {
    [self submitSaveFile:request_id payload:payload];
  } else {
    XiaotuNativeIoFail(request_id, op,
                       XiaotuNativeCode(xiaotu::host::kNativeIoCodeUnknownOp),
                       @"未知的 native_io 操作");
  }
}

- (void)submitOpenFile:(NSString*)request_id payload:(NSDictionary*)payload {
  NSOpenPanel* panel = [NSOpenPanel openPanel];
  XiaotuConfigureOpenPanel(panel, payload);
  XiaotuNativeIoTrackPanel(panel, request_id);
  void (^done)(NSModalResponse) = ^(NSModalResponse result) {
    XiaotuNativeIoUntrackPanel(request_id);
    if (result != NSModalResponseOK || panel.URL == nil) {
      XiaotuNativeIoFinishCanceled(request_id, @"openFile");
      return;
    }
    XiaotuNativeIoScheduleRead(request_id, panel.URL);
  };
  XiaotuPresentModalPanel(panel, self.window, done);
}

- (void)submitSaveFile:(NSString*)request_id payload:(NSDictionary*)payload {
  NSString* filename =
      [payload[@"filename"] isKindOfClass:[NSString class]] ? payload[@"filename"] : @"";
  NSString* base64 =
      [payload[@"base64"] isKindOfClass:[NSString class]] ? payload[@"base64"] : @"";
  if (filename.length == 0) {
    XiaotuNativeIoFail(request_id, @"saveFile",
                       XiaotuNativeCode(xiaotu::host::kNativeIoCodeInvalidRequest),
                       @"缺少文件名");
    return;
  }
  NSSavePanel* panel = [NSSavePanel savePanel];
  panel.nameFieldStringValue = filename;
  panel.canCreateDirectories = YES;
  XiaotuNativeIoTrackPanel(panel, request_id);
  void (^done)(NSModalResponse) = ^(NSModalResponse result) {
    XiaotuNativeIoUntrackPanel(request_id);
    if (result != NSModalResponseOK || panel.URL == nil) {
      XiaotuNativeIoFinishCanceled(request_id, @"saveFile");
      return;
    }
    XiaotuNativeIoScheduleWrite(request_id, panel.URL, base64);
  };
  XiaotuPresentModalPanel(panel, self.window, done);
}

@end
