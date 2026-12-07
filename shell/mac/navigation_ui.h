#pragma once

#import <WebKit/WebKit.h>

@interface XiaotuOpenPanelDelegate : NSObject <WKUIDelegate>
@end

// 打开/保存面板的默认目录：优先 Downloads，不可用时回退 Documents。
NSURL* XiaotuDefaultDownloadsURL(void);

// 只允许 http/https 交给系统浏览器；scheme 校验保持大小写敏感。
BOOL XiaotuOpenExternalURL(NSString* url_text);

// 低版本阻断页；所有服务端字段与当前地址都先做 HTML 转义。
NSString* XiaotuBlockingHTML(NSString* minimum, NSString* current, NSString* appURL);
