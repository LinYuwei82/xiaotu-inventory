#pragma once

#import <WebKit/WebKit.h>

@interface XiaotuExportHandler : NSObject <WKScriptMessageHandler>
@property(nonatomic, weak) NSWindow* window;
- (NSData*)decodeBinary:(NSString*)base64;
- (void)saveExportPanel:(NSString*)filename content:(NSString*)content binary:(NSData*)binary;
- (void)writeExportAtURL:(NSURL*)url content:(NSString*)content binary:(NSData*)binary;
@end
