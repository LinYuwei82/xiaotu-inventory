#pragma once

#import <WebKit/WebKit.h>

NS_ASSUME_NONNULL_BEGIN

@interface XiaotuNativeIoHandler : NSObject <WKScriptMessageHandlerWithReply>
@property(nonatomic, weak) WKWebView* webview;
@property(nonatomic, weak) NSWindow* window;
- (void)submitOpenFile:(NSString*)request_id payload:(NSDictionary*)payload;
- (void)submitSaveFile:(NSString*)request_id payload:(NSDictionary*)payload;
@end

// 结果帧通过这个弱引用回到当前 shell WebView；窗口关闭时解除并清空请求。
void XiaotuNativeIoSetActiveWebView(WKWebView* _Nullable webview);
void XiaotuNativeIoWindowWillClose(void);

NS_ASSUME_NONNULL_END
