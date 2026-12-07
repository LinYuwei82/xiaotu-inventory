#import "print_handler.h"

#import "print_bridge.h"

@implementation XiaotuPrintHandler (Printing)

// Cmd+P：没有模板参数时用系统共享打印设置走同一条打印链路，不弹自定义错误。
- (void)printDocument:(id)sender {
  (void)sender;
  [self printDocumentWithPaper:nil];
}

- (BOOL)validateMenuItem:(NSMenuItem*)menuItem {
  if (menuItem.action == @selector(printDocument:)) {
    return self.webview != nil;
  }
  return YES;
}

- (void)presentPrintFailure:(NSString*)message {
  NSAlert* alert = [[NSAlert alloc] init];
  alert.messageText = @"打印无法开始";
  alert.informativeText = message.length > 0 ? message : @"打印参数无效。";
  [alert addButtonWithTitle:@"好"];
  if (self.window != nil) {
    [alert beginSheetModalForWindow:self.window completionHandler:nil];
  } else {
    [alert runModal];
  }
}

- (void)printDocumentWithPaper:(NSDictionary*)paper {
  if (self.webview == nil) {
    [self presentPrintFailure:@"页面尚未加载完成，请稍后重试。"];
    return;
  }
  // 复制一份共享设置，避免本次模板的纸型 / 边距留在进程级单例里影响后续打印。
  NSPrintInfo* info = [[NSPrintInfo sharedPrintInfo] copy];
  NSString* failure = nil;
  if (!XiaotuApplyPaper(info, paper, &failure)) {
    [self presentPrintFailure:failure];
    return;
  }
  NSPrintOperation* operation = [self.webview printOperationWithPrintInfo:info];
  if (operation == nil) {
    [self presentPrintFailure:@"系统未能创建打印任务。"];
    return;
  }
  [operation runOperation];
}

// 不弹系统打印面板：用同一条打印链路把页面写成 PDF 文件。
// 前端在调用前已经挂好打印视图，完成或取消后由 JS 负责清理。
- (void)finishPdfWithResult:(NSString*)result {
  NSString* script = [NSString
      stringWithFormat:@"window.xiaotuPdfDone && window.xiaotuPdfDone('%@');", result];
  [self.webview evaluateJavaScript:script completionHandler:nil];
}

- (void)savePdfWithFilename:(NSString*)filename paper:(NSDictionary*)paper {
  if (self.webview == nil) return;
  NSSavePanel* panel = [NSSavePanel savePanel];
  panel.nameFieldStringValue = filename.length > 0 ? filename : @"export.pdf";
  panel.canCreateDirectories = YES;
  __weak XiaotuPrintHandler* weak_self = self;
  [panel beginSheetModalForWindow:self.window
                completionHandler:^(NSModalResponse result) {
                  XiaotuPrintHandler* strong_self = weak_self;
                  if (strong_self == nil) return;
                  if (result != NSModalResponseOK || panel.URL == nil) {
                    [strong_self finishPdfWithResult:@"cancel"];
                    return;
                  }
                  [strong_self savePDFAtURL:panel.URL paper:paper];
                }];
}

- (void)savePDFAtURL:(NSURL*)url paper:(NSDictionary*)paper {
  NSPrintInfo* info = [[NSPrintInfo sharedPrintInfo] copy];
  NSString* failure = nil;
  if (!XiaotuApplyPaper(info, paper, &failure)) {
    // 保存面板已关闭，错误用弹窗告知；同时让前端恢复按钮状态。
    [self presentPrintFailure:failure];
    [self finishPdfWithResult:@"error"];
    return;
  }
  [info setJobDisposition:NSPrintSaveJob];
  [[info dictionary] setObject:url forKey:NSPrintJobSavingURL];
  NSPrintOperation* operation = [self.webview printOperationWithPrintInfo:info];
  if (operation == nil) {
    [self finishPdfWithResult:@"error"];
    return;
  }
  [operation setShowsPrintPanel:NO];
  [operation setShowsProgressPanel:NO];
  // WKWebView 的分页是异步的：页数与每页内容要等 WebKit 进程回报。
  // runOperation 起的是不依附窗口的模态会话，不会为打印视图泵这些
  // 回调，分页没完成就开始出纸，产出的是一叠空白页（本机实测无限页）。
  // 挂到窗口的模态会话后由窗口的 run loop 驱动 WebKit 回调，分页完成
  // 再落盘（实测 1 页有效 PDF），所以这里必须要求有窗口。
  [self runPdfOperation:operation];
}

- (void)runPdfOperation:(NSPrintOperation*)operation {
  if (self.window == nil) {
    [self finishPdfWithResult:@"error"];
    return;
  }
  [operation runOperationModalForWindow:self.window
                               delegate:self
                         didRunSelector:@selector(pdfOperationDidRun:success:contextInfo:)
                            contextInfo:NULL];
}

- (void)pdfOperationDidRun:(NSPrintOperation*)operation
                   success:(BOOL)success
               contextInfo:(void*)context {
  (void)operation;
  (void)context;
  [self finishPdfWithResult:success ? @"ok" : @"error"];
}

@end
