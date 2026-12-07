#import "print_handler.h"

@implementation XiaotuPrintHandler

- (void)userContentController:(WKUserContentController*)controller
      didReceiveScriptMessage:(WKScriptMessage*)message {
  (void)controller;
  if ([message.name isEqualToString:@"xiaotuPrint"]) {
    [self handlePrintMessage:message];
  } else if ([message.name isEqualToString:@"xiaotuPrintPdf"]) {
    [self handlePrintPdfMessage:message];
  }
}

- (void)handlePrintMessage:(WKScriptMessage*)message {
  NSDictionary* body = [message.body isKindOfClass:[NSDictionary class]] ? message.body : nil;
  NSDictionary* paper =
      [body[@"paper"] isKindOfClass:[NSDictionary class]] ? body[@"paper"] : nil;
  [self printDocumentWithPaper:paper];
}

- (void)handlePrintPdfMessage:(WKScriptMessage*)message {
  NSDictionary* body = message.body;
  NSString* filename =
      [body isKindOfClass:[NSDictionary class]] &&
              [body[@"filename"] isKindOfClass:[NSString class]]
          ? body[@"filename"]
          : @"export.pdf";
  NSDictionary* paper =
      [body isKindOfClass:[NSDictionary class]] &&
              [body[@"paper"] isKindOfClass:[NSDictionary class]]
          ? body[@"paper"]
          : nil;
  [self savePdfWithFilename:filename paper:paper];
}

@end
