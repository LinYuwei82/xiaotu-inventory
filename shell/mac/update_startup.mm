#import "update_startup.h"

#include <cstdlib>

#import "navigation_ui.h"
#import "shell_window.h"
#import "updater.h"

void XiaotuStartUpdateServices(NSURL* nsurl) {
  // 清单地址与通道来自 Info.plist；health 只用于 min_supported 握手。
  // XIAOTU_UPDATE_URL 环境变量覆盖清单地址（本地端到端测试用，与 win 壳同款）。
  NSString* manifest_url =
      [[NSBundle mainBundle] objectForInfoDictionaryKey:@"XiaotuUpdateManifestURL"];
  const char* update_url_env = getenv("XIAOTU_UPDATE_URL");
  if (update_url_env != nullptr && *update_url_env) {
    manifest_url = [NSString stringWithUTF8String:update_url_env];
  }
  NSString* update_channel =
      [[NSBundle mainBundle] objectForInfoDictionaryKey:@"XiaotuUpdateChannel"];
  NSString* health_base = nil;
  if (nsurl.scheme.length > 0 && nsurl.host.length > 0) {
    health_base = [NSString stringWithFormat:@"%@://%@%@", nsurl.scheme, nsurl.host,
                                             nsurl.port != nil
                                                 ? [@":" stringByAppendingString:
                                                                 nsurl.port.stringValue]
                                                 : @""];
  }
  [[XiaotuUpdater shared] startWithManifestURL:manifest_url
                                   healthBase:health_base
                                      channel:update_channel ?: @"stable"];
}

void XiaotuCheckMinimumSupportedVersion(NSString* pageURL) {
  // 启动即做一次轻量握手：低于服务端最低支持版本时直接换成“必须升级”阻塞页。
  [[XiaotuUpdater shared] checkMinSupportedVersionWithCompletion:^(NSDictionary* result) {
    if (result == nil || ![result[@"blocked"] boolValue]) return;
    NSString* minimum = result[@"minimum"] ?: @"";
    NSString* current = result[@"current"] ?: @"";
    NSLog(@"[xiaotu] 当前版本 %@ 低于服务端最低支持版本 %@，已阻断进入", current, minimum);
    [xiaotu::platform::mac::shell_webview()
        loadHTMLString:XiaotuBlockingHTML(minimum, current, pageURL)
               baseURL:nil];
  }];
}
