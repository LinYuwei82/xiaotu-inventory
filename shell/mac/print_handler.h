#pragma once

#import <Cocoa/Cocoa.h>
#import <WebKit/WebKit.h>

@interface XiaotuPrintHandler : NSObject <WKScriptMessageHandler, NSMenuItemValidation>
@property(nonatomic, weak) WKWebView* webview;
@property(nonatomic, weak) NSWindow* window;
- (void)handlePrintMessage:(WKScriptMessage*)message;
- (void)handlePrintPdfMessage:(WKScriptMessage*)message;
@end

@interface XiaotuPrintHandler (Printing)
- (void)printDocument:(id)sender;
- (BOOL)validateMenuItem:(NSMenuItem*)menuItem;
- (void)printDocumentWithPaper:(NSDictionary*)paper;
- (void)savePdfWithFilename:(NSString*)filename paper:(NSDictionary*)paper;
- (void)savePDFAtURL:(NSURL*)url paper:(NSDictionary*)paper;
- (void)presentPrintFailure:(NSString*)message;
- (void)finishPdfWithResult:(NSString*)result;
- (void)runPdfOperation:(NSPrintOperation*)operation;
- (void)pdfOperationDidRun:(NSPrintOperation*)operation
                   success:(BOOL)success
               contextInfo:(void*)context;
@end
