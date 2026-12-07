#import "update_recovery_cleanup.h"

#import <Foundation/Foundation.h>

namespace {
NSString* const kLegacyDirsCleanedKey = @"XiaotuUpdateLegacyDirsCleaned";
}

void XiaotuCleanLegacyUpdateDirsOnce() {
  NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
  if ([defaults boolForKey:kLegacyDirsCleanedKey]) return;
  NSFileManager* manager = [NSFileManager defaultManager];
  NSURL* base = [manager URLForDirectory:NSApplicationSupportDirectory
                                inDomain:NSUserDomainMask
                       appropriateForURL:nil
                                  create:NO
                                   error:NULL];
  if (base != nil) {
    NSURL* previous = [base URLByAppendingPathComponent:@"com.simem.xiaotu/previous"
                                            isDirectory:YES];
    NSURL* updates = [base URLByAppendingPathComponent:@"com.simem.xiaotu/updates"
                                           isDirectory:YES];
    [manager removeItemAtURL:previous error:NULL];
    [manager removeItemAtURL:updates error:NULL];
  }
  [defaults setBool:YES forKey:kLegacyDirsCleanedKey];
}
