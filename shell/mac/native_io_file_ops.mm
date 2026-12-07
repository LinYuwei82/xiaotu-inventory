#import "native_io_internal.h"

void XiaotuNativeIoScheduleRead(NSString* request_id, NSURL* url) {
  NSString* key = url.path.stringByStandardizingPath ?: url.path;
  const auto queued_at = std::chrono::steady_clock::now();
  XiaotuNativeIoRunner().post(XiaotuStdString(key), [request_id, url, queued_at] {
    XiaotuNativeIoReadFile(request_id, url, queued_at);
  });
}

void XiaotuNativeIoScheduleWrite(NSString* request_id, NSURL* url, NSString* base64) {
  NSString* key = url.path.stringByStandardizingPath ?: url.path;
  const auto queued_at = std::chrono::steady_clock::now();
  XiaotuNativeIoRunner().post(XiaotuStdString(key), [request_id, url, base64, queued_at] {
    XiaotuNativeIoWriteFile(request_id, url, base64, queued_at);
  });
}

void XiaotuNativeIoReadFile(NSString* request_id, NSURL* url,
                            std::chrono::steady_clock::time_point queued_at) {
  if (!XiaotuNativeIoClaimWorker(request_id)) return;
  const auto started_at = std::chrono::steady_clock::now();
  NSNumber* file_size = nil;
  [url getResourceValue:&file_size forKey:NSURLFileSizeKey error:nil];
  if (file_size != nil && file_size.unsignedLongLongValue > 100ULL * 1024 * 1024) {
    XiaotuNativeIoFinishTimed(
        request_id, @"openFile", XiaotuNativeCode(xiaotu::host::kNativeIoStatusError),
        XiaotuNativeCode(xiaotu::host::kNativeIoCodeFileTooLarge), @"文件超过 100MB 上限",
        nil, queued_at, started_at);
    return;
  }
  NSData* data = [NSData dataWithContentsOfURL:url options:0 error:nil];
  if (data == nil) {
    XiaotuNativeIoFinishTimed(
        request_id, @"openFile", XiaotuNativeCode(xiaotu::host::kNativeIoStatusError),
        XiaotuNativeCode(xiaotu::host::kNativeIoCodeReadFailed), @"读取文件失败", nil,
        queued_at, started_at);
    return;
  }
  NSString* base64 = [data base64EncodedStringWithOptions:0];
  if (base64 == nil) {
    XiaotuNativeIoFinishTimed(
        request_id, @"openFile", XiaotuNativeCode(xiaotu::host::kNativeIoStatusError),
        XiaotuNativeCode(xiaotu::host::kNativeIoCodeEncodeFailed), @"base64 编码失败", nil,
        queued_at, started_at);
    return;
  }
  NSDictionary* out = @{
    @"name" : url.lastPathComponent ?: @"",
    @"base64" : base64,
    @"size" : @(data.length),
  };
  XiaotuNativeIoFinishTimed(
      request_id, @"openFile", XiaotuNativeCode(xiaotu::host::kNativeIoStatusOk),
      XiaotuNativeCode(xiaotu::host::kNativeIoCodeOk), nil, out, queued_at, started_at);
}

void XiaotuNativeIoWriteFile(NSString* request_id, NSURL* url, NSString* base64,
                             std::chrono::steady_clock::time_point queued_at) {
  if (!XiaotuNativeIoClaimWorker(request_id)) return;
  const auto started_at = std::chrono::steady_clock::now();
  NSData* data = nil;
  if (base64.length == 0) {
    data = [NSData data];
  } else {
    data = [[NSData alloc] initWithBase64EncodedString:base64 options:0];
  }
  if (data == nil) {
    XiaotuNativeIoFinishTimed(
        request_id, @"saveFile", XiaotuNativeCode(xiaotu::host::kNativeIoStatusError),
        XiaotuNativeCode(xiaotu::host::kNativeIoCodeDecodeFailed),
        @"导出内容不是合法的 base64", nil, queued_at, started_at);
    return;
  }
  NSError* error = nil;
  if (![data writeToURL:url options:NSDataWritingAtomic error:&error]) {
    XiaotuNativeIoFinishTimed(
        request_id, @"saveFile", XiaotuNativeCode(xiaotu::host::kNativeIoStatusError),
        XiaotuNativeCode(xiaotu::host::kNativeIoCodeWriteFailed), @"写入文件失败", nil,
        queued_at, started_at);
    return;
  }
  XiaotuNativeIoFinishTimed(
      request_id, @"saveFile", XiaotuNativeCode(xiaotu::host::kNativeIoStatusOk),
      XiaotuNativeCode(xiaotu::host::kNativeIoCodeOk), nil, @{@"bytes" : @(data.length)},
      queued_at, started_at);
}
