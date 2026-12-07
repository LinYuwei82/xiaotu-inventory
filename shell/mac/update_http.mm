#import "update_http.h"

namespace {

NSURLSession* XiaotuMakeUpdateSession(NSURL* url, NSURLRequest** requestOut) {
  NSURLSessionConfiguration* config = [NSURLSessionConfiguration ephemeralSessionConfiguration];
  config.timeoutIntervalForRequest = kXiaotuUpdateRequestTimeout;
  config.timeoutIntervalForResource = kXiaotuUpdateRequestTimeout;
  NSURLSession* session = [NSURLSession sessionWithConfiguration:config];
  *requestOut = [NSURLRequest requestWithURL:url
                                 cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                             timeoutInterval:kXiaotuUpdateRequestTimeout];
  return session;
}

long XiaotuUpdateWaitNanoseconds() {
  return static_cast<int64_t>((kXiaotuUpdateRequestTimeout + 1) * NSEC_PER_SEC);
}

// 响应体解析：HTTP 非 200 由调用方先行拦截，这里只区分「空响应」与「非 JSON 对象」。
NSDictionary* XiaotuParseUpdateResponse(NSData* data, NSURLResponse* response,
                                        NSString** failureOut) {
  if (data == nil) {
    if ([response isKindOfClass:[NSHTTPURLResponse class]]) *failureOut = @"响应为空";
    return nil;
  }
  NSDictionary* parsed = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
  if ([parsed isKindOfClass:[NSDictionary class]]) return parsed;
  if ([response isKindOfClass:[NSHTTPURLResponse class]]) *failureOut = @"响应不是 JSON 对象";
  return nil;
}

}  // namespace

NSDictionary* XiaotuFetchJSON(NSURL* url, NSString** errorOut) {
  __block NSDictionary* result = nil;
  __block NSString* failure = nil;
  dispatch_semaphore_t done = dispatch_semaphore_create(0);
  NSURLRequest* request = nil;
  NSURLSession* session = XiaotuMakeUpdateSession(url, &request);
  [[session dataTaskWithRequest:request
              completionHandler:^(NSData* data, NSURLResponse* response, NSError* error) {
                if (error != nil) {
                  failure = [NSString stringWithFormat:@"网络错误 %ld：%@",
                             static_cast<long>(error.code),
                             error.localizedDescription ?: @"unknown"];
                } else if ([response isKindOfClass:[NSHTTPURLResponse class]] &&
                           static_cast<NSHTTPURLResponse*>(response).statusCode != 200) {
                  failure = [NSString stringWithFormat:
                                         @"HTTP %ld",
                                     static_cast<long>(
                                         static_cast<NSHTTPURLResponse*>(response).statusCode)];
                } else {
                  NSString* parse_failure = nil;
                  result = XiaotuParseUpdateResponse(data, response, &parse_failure);
                  if (parse_failure != nil) failure = parse_failure;
                }
                dispatch_semaphore_signal(done);
              }] resume];
  const long wait = dispatch_semaphore_wait(
      done, dispatch_time(DISPATCH_TIME_NOW, XiaotuUpdateWaitNanoseconds()));
  if (wait != 0) {
    failure = [NSString stringWithFormat:@"请求超时（%gs）", kXiaotuUpdateRequestTimeout];
  }
  [session invalidateAndCancel];
  if (result == nil && errorOut != nullptr) *errorOut = failure ?: @"未知原因";
  return result;
}

bool XiaotuFetchRawBody(NSURL* url, std::string& body, std::string& err) {
  __block BOOL ok = NO;
  __block NSData* payload = nil;
  __block NSString* failure = nil;
  dispatch_semaphore_t done = dispatch_semaphore_create(0);
  NSURLRequest* request = nil;
  NSURLSession* session = XiaotuMakeUpdateSession(url, &request);
  [[session dataTaskWithRequest:request
              completionHandler:^(NSData* data, NSURLResponse* response, NSError* error) {
                if (error != nil) {
                  failure = [NSString stringWithFormat:@"网络错误 %ld：%@",
                             static_cast<long>(error.code),
                             error.localizedDescription ?: @"unknown"];
                } else if ([response isKindOfClass:[NSHTTPURLResponse class]] &&
                           static_cast<NSHTTPURLResponse*>(response).statusCode != 200) {
                  failure = [NSString stringWithFormat:
                                         @"HTTP %ld",
                                     static_cast<long>(
                                         static_cast<NSHTTPURLResponse*>(response).statusCode)];
                } else if (data.length == 0) {
                  failure = @"响应为空";
                } else {
                  payload = data;
                  ok = YES;
                }
                dispatch_semaphore_signal(done);
              }] resume];
  const long wait = dispatch_semaphore_wait(
      done, dispatch_time(DISPATCH_TIME_NOW, XiaotuUpdateWaitNanoseconds()));
  if (wait != 0) {
    failure = [NSString stringWithFormat:@"请求超时（%gs）", kXiaotuUpdateRequestTimeout];
  }
  [session invalidateAndCancel];
  if (!ok) {
    err = failure.UTF8String ?: "未知原因";
    return false;
  }
  body.assign(static_cast<const char*>(payload.bytes), payload.length);
  return true;
}
