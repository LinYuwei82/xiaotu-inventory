#pragma once

#import <Cocoa/Cocoa.h>
#import <WebKit/WebKit.h>

@interface XiaotuStateHandler : NSObject <WKScriptMessageHandler>
@end

@interface XiaotuAppDelegate : NSObject <NSApplicationDelegate>
- (void)showAboutPanel:(id)sender;
@end

@interface XiaotuWindowDelegate : NSObject <NSWindowDelegate>
@end

// 前端最近一次推送的未保存/提交在途状态；关闭窗口与 Cmd+Q 共用。
void XiaotuSetDirty(BOOL dirty);
BOOL XiaotuConfirmExitIfDirty(void);
