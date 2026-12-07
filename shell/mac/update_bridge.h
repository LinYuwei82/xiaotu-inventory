#pragma once

#import <WebKit/WebKit.h>

@interface XiaotuUpdateHandler : NSObject <WKScriptMessageHandler>
@property(nonatomic, weak) WKWebView* webview;

- (void)callUpdateCallback:(NSString*)callback payload:(NSDictionary*)payload;
- (void)handleUpdateMessage:(WKScriptMessage*)message;
- (void)checkNow;
- (void)sendStatus;
- (void)installUpdate;
- (void)setOptions:(NSDictionary*)body;
@end
