#import "file_export.h"

@implementation XiaotuExportHandler

- (void)userContentController:(WKUserContentController*)controller
      didReceiveScriptMessage:(WKScriptMessage*)message {
  (void)controller;
  if (![message.body isKindOfClass:[NSDictionary class]]) return;
  NSDictionary* body = message.body;
  NSString* filename = [body[@"filename"] isKindOfClass:[NSString class]] ? body[@"filename"]
                                                                        : @"report.csv";
  NSString* content = [body[@"content"] isKindOfClass:[NSString class]] ? body[@"content"] : @"";
  NSString* content_base64 =
      [body[@"contentBase64"] isKindOfClass:[NSString class]] ? body[@"contentBase64"] : nil;
  NSData* binary = [self decodeBinary:content_base64];
  [self saveExportPanel:filename content:content binary:binary];
}

- (NSData*)decodeBinary:(NSString*)base64 {
  if (base64 == nil) return nil;
  return [[NSData alloc] initWithBase64EncodedString:base64 options:0];
}

- (void)saveExportPanel:(NSString*)filename
                 content:(NSString*)content
                  binary:(NSData*)binary {
  NSSavePanel* panel = [NSSavePanel savePanel];
  panel.nameFieldStringValue = filename;
  panel.canCreateDirectories = YES;
  [panel beginSheetModalForWindow:self.window
                completionHandler:^(NSModalResponse result) {
                  if (result != NSModalResponseOK || panel.URL == nil) return;
                  [self writeExportAtURL:panel.URL content:content binary:binary];
                }];
}

- (void)writeExportAtURL:(NSURL*)url content:(NSString*)content binary:(NSData*)binary {
  if (binary != nil) {
    [binary writeToURL:url atomically:YES];
    return;
  }
  [content writeToURL:url atomically:YES encoding:NSUTF8StringEncoding error:NULL];
}

@end
