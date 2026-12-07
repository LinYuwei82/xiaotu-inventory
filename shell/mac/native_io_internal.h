#pragma once

#import <Cocoa/Cocoa.h>

#include <chrono>
#include <string>

#include "../common/native_io_ipc.h"
#include "mac_native_io.h"

NS_ASSUME_NONNULL_BEGIN

@interface XiaotuNativeIoHandler (Internal)
- (void)cancelRequest:(NSDictionary*)body
         replyHandler:(void (^)(id _Nullable, NSString* _Nullable))replyHandler;
- (void)dispatchRequest:(NSDictionary*)body
           replyHandler:(void (^)(id _Nullable, NSString* _Nullable))replyHandler;
- (void)performOperation:(NSString*)op
               requestID:(NSString*)request_id
                 payload:(NSDictionary*)payload;
@end

std::string XiaotuStdString(NSString* text);
NSString* XiaotuNativeCode(const char* code);
double XiaotuElapsedMs(std::chrono::steady_clock::time_point from,
                       std::chrono::steady_clock::time_point to);

xiaotu::host::NativeIoRequestRegistry& XiaotuNativeIoRegistry();
xiaotu::host::SerialTaskRunner& XiaotuNativeIoRunner();

NSDictionary* XiaotuNativeIoFrame(NSString* request_id, NSString* op, NSString* status,
                                  NSString* code, NSString* _Nullable message,
                                  NSDictionary* _Nullable payload, double queue_ms, double io_ms);
void XiaotuFinishNativeIo(NSString* request_id, NSDictionary* frame);
void XiaotuNativeIoFail(NSString* request_id, NSString* op, NSString* code, NSString* message);
void XiaotuNativeIoFinishCanceled(NSString* request_id, NSString* op);
void XiaotuNativeIoFinishTimed(NSString* request_id, NSString* op, NSString* status,
                               NSString* code, NSString* _Nullable message,
                               NSDictionary* _Nullable payload,
                               std::chrono::steady_clock::time_point queued_at,
                               std::chrono::steady_clock::time_point started_at);
bool XiaotuNativeIoClaimWorker(NSString* request_id);
void XiaotuNativeIoScheduleRead(NSString* request_id, NSURL* url);
void XiaotuNativeIoScheduleWrite(NSString* request_id, NSURL* url, NSString* base64);
void XiaotuNativeIoReadFile(NSString* request_id, NSURL* url,
                            std::chrono::steady_clock::time_point queued_at);
void XiaotuNativeIoWriteFile(NSString* request_id, NSURL* url, NSString* base64,
                             std::chrono::steady_clock::time_point queued_at);

void XiaotuNativeIoTrackPanel(NSSavePanel* panel, NSString* request_id);
void XiaotuNativeIoUntrackPanel(NSString* request_id);
void XiaotuNativeIoCancelPanel(NSString* request_id);
void XiaotuPresentModalPanel(NSSavePanel* panel, NSWindow* window,
                             void (^completion)(NSModalResponse result));
void XiaotuConfigureOpenPanel(NSOpenPanel* panel, NSDictionary* payload);

NS_ASSUME_NONNULL_END
