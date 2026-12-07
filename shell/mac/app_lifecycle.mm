#import "app_lifecycle.h"

#import "mac_native_io.h"

// 前端通过 xiaotuState 推送「是否有未保存内容 / 提交是否在途」。
// windowShouldClose 与 applicationShouldTerminate 都必须同步返回，不能在这里等
// evaluateJavaScript 完成（那会死锁在主线程），所以只读前端最近一次推来的值。
static BOOL g_xiaotuDirty = NO;

void XiaotuSetDirty(BOOL dirty) {
  g_xiaotuDirty = dirty;
}

// 有未保存内容才拦：平时点红叉或 Cmd+Q 直接退出，不弹无谓的确认。
// 按钮顺序固定为「取消 / 退出」：先加的是默认按钮，回车即取消。
BOOL XiaotuConfirmExitIfDirty(void) {
  if (!g_xiaotuDirty) {
    return YES;
  }
  NSAlert* alert = [[NSAlert alloc] init];
  alert.alertStyle = NSAlertStyleWarning;
  alert.messageText = @"还有未保存的内容";
  alert.informativeText = @"现在退出会丢失当前录入或尚未提交的修改。";
  [alert addButtonWithTitle:@"取消"];
  [alert addButtonWithTitle:@"退出"];
  const BOOL quit = [alert runModal] == NSAlertSecondButtonReturn;
  if (quit) {
    // 已在退出路径上确认过：清标记，避免随后 applicationShouldTerminate 再弹一次。
    g_xiaotuDirty = NO;
  }
  return quit;
}

@implementation XiaotuStateHandler
- (void)userContentController:(WKUserContentController*)controller
      didReceiveScriptMessage:(WKScriptMessage*)message {
  (void)controller;
  NSDictionary* body = [message.body isKindOfClass:[NSDictionary class]] ? message.body : nil;
  XiaotuSetDirty([body[@"dirty"] boolValue]);
}
@end

@implementation XiaotuAppDelegate
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)sender {
  return YES;
}

// 关于面板：Version/构建号由标准面板自动读 Info.plist（CFBundleShortVersionString /
// CFBundleVersion，打包脚本注入），credits 补应用简介与主页，与 Windows 壳关于框对齐。
- (void)showAboutPanel:(id)sender {
  (void)sender;
  // 裸 HTML 字符串会被按 NSAttributedString HTML 导入的默认字体渲染
  // （Times-Roman 12pt，中文回退宋体），与面板系统字体不搭；
  // 这里直接构造 NSAttributedString，显式用系统字体 11pt。
  NSMutableParagraphStyle* para = [[NSMutableParagraphStyle alloc] init];
  para.alignment = NSTextAlignmentCenter;
  NSMutableDictionary* base = [NSMutableDictionary dictionary];
  base[NSFontAttributeName] = [NSFont systemFontOfSize:11];
  base[NSForegroundColorAttributeName] = [NSColor labelColor];
  base[NSParagraphStyleAttributeName] = para;
  NSAttributedString* intro =
      [[NSAttributedString alloc] initWithString:@"小微企业进销存与库存管理" attributes:base];
  NSMutableDictionary* link = [base mutableCopy];
  link[NSLinkAttributeName] = [NSURL URLWithString:@"https://xiaotu.online"];
  NSAttributedString* homepage =
      [[NSAttributedString alloc] initWithString:@"https://xiaotu.online" attributes:link];
  [NSApp orderFrontStandardAboutPanelWithOptions:@{
    NSAboutPanelOptionCredits : @[ intro, homepage ]
  }];
}

// Cmd+Q 与窗口关闭是两条独立路径，必须都走同一个判断，只拦一条等于没拦。
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)sender {
  (void)sender;
  return XiaotuConfirmExitIfDirty() ? NSTerminateNow : NSTerminateCancel;
}
@end

@implementation XiaotuWindowDelegate
- (BOOL)windowShouldClose:(NSWindow*)sender {
  (void)sender;
  return XiaotuConfirmExitIfDirty();
}

// 壳窗口被全局 g_shell_window 强持有（1.0.17 窗口先行复用），关闭后不会自动释放，
// AppKit 的「最后一个窗口关闭即退出」因此永不触发——点红叉只收掉窗口，
// 进程带 0 个可见窗口继续活着，Dock 图标一直挂着。这里显式补上终止。
// dispatch_async 是避免在关闭通知回调里重入 AppKit 的关闭流程。
- (void)windowWillClose:(NSNotification*)notification {
  (void)notification;
  XiaotuNativeIoWindowWillClose();
  dispatch_async(dispatch_get_main_queue(), ^{
    [NSApp terminate:nil];
  });
}
@end
