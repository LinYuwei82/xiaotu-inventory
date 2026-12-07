#pragma once

#import <Cocoa/Cocoa.h>

// paper == nil 表示 Cmd+P 使用共享设置；非法纸型返回 NO 并给出可见错误。
BOOL XiaotuApplyPaper(NSPrintInfo* info, NSDictionary* paper, NSString** failure);
