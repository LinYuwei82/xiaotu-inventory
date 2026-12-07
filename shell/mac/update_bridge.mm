#import "update_bridge.h"

#import "updater.h"

@implementation XiaotuUpdateHandler

- (void)userContentController:(WKUserContentController*)controller
      didReceiveScriptMessage:(WKScriptMessage*)message {
  (void)controller;
  [self handleUpdateMessage:message];
}

// 更新桥：四个方法都通过 evaluateJavaScript 异步回调，前端封装为 Promise。
// 契约见 shell/mac/updater.h 的桥方法声明；原生侧不生成任何界面。
- (void)callUpdateCallback:(NSString*)callback payload:(NSDictionary*)payload {
  NSData* data = [NSJSONSerialization dataWithJSONObject:payload ?: @{} options:0 error:nil];
  NSString* json = data != nil ? [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding]
                               : @"null";
  NSString* script =
      [NSString stringWithFormat:@"window.%@ && window.%@(%@);", callback, callback, json];
  dispatch_async(dispatch_get_main_queue(), ^{
    [self.webview evaluateJavaScript:script completionHandler:nil];
  });
}

- (void)handleUpdateMessage:(WKScriptMessage*)message {
  NSDictionary* body = [message.body isKindOfClass:[NSDictionary class]] ? message.body : @{};
  if ([message.name isEqualToString:@"xiaotuUpdateCheckNow"]) {
    [self checkNow];
  } else if ([message.name isEqualToString:@"xiaotuUpdateStatus"]) {
    [self sendStatus];
  } else if ([message.name isEqualToString:@"xiaotuUpdateInstall"]) {
    [self installUpdate];
  } else if ([message.name isEqualToString:@"xiaotuUpdateOptions"]) {
    [self setOptions:body];
  }
}

- (void)checkNow {
  [[XiaotuUpdater shared] checkNowWithCompletion:^(NSDictionary* result) {
    [self callUpdateCallback:@"xiaotuUpdateCheckDone" payload:result];
  }];
}

- (void)sendStatus {
  [self callUpdateCallback:@"xiaotuUpdateStatusDone" payload:[[XiaotuUpdater shared] status]];
}

- (void)installUpdate {
  [[XiaotuUpdater shared] installUpdateWithCompletion:^(NSDictionary* result) {
    [self callUpdateCallback:@"xiaotuUpdateInstallDone" payload:result];
  }];
}

- (void)setOptions:(NSDictionary*)body {
  [[XiaotuUpdater shared] setOptions:body
                          completion:^(NSDictionary* result) {
                            [self callUpdateCallback:@"xiaotuUpdateOptionsDone" payload:result];
                          }];
}

@end
