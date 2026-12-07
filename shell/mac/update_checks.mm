#import "updater_internal.h"

#include "xiaotu/log.h"
#include "xiaotu/update.h"
#include "update_http.h"

@implementation XiaotuUpdater (UpdateCheckActions)

- (void)checkNowWithCompletion:(void (^)(NSDictionary<NSString*, id>* result))completion {
  if (self.manifestURL.length == 0) {
    [self respond:@{
      @"ok" : @NO,
      @"code" : XiaotuUpdateCode(xiaotu::host::kCodeNotConfigured),
      @"update_available" : @NO,
      @"status" : [self status],
    }
        completion:completion];
    return;
  }
  dispatch_async(self.queue, ^{
    [self runManualCheckAndRespond:completion];
  });
}

- (void)runManualCheckAndRespond:
    (void (^)(NSDictionary<NSString*, id>* result))completion {
  const bool judged = _engine->check(true);
  nlohmann::json s = [self engineStatus];
  const bool hasPending = !XiaotuUpdateJString(s, "version").empty();
  [self armTimerOnQueue];
  [self respond:@{
    @"ok" : @(judged),
    @"code" : judged ? XiaotuUpdateCode(xiaotu::host::kCodeChecked)
                     : XiaotuUpdateCode(xiaotu::host::kCodeCheckFailed),
    @"update_available" : @(hasPending),
    @"status" : [self status],
  }
      completion:completion];
}

- (void)checkMinSupportedVersionWithCompletion:
    (void (^)(NSDictionary<NSString*, id>* result))completion {
  NSString* base = self.healthBase;
  if (base.length == 0) {
    [self respond:@{@"blocked" : @NO} completion:completion];
    return;
  }
  dispatch_async(self.queue, ^{
    [self performMinimumVersionCheck:base completion:completion];
  });
}

@end

@implementation XiaotuUpdater (UpdateScheduling)

- (void)performMinimumVersionCheck:(NSString*)base
                        completion:(void (^)(NSDictionary<NSString*, id>* result))completion {
  NSDictionary* health = XiaotuFetchJSON(
      [NSURL URLWithString:[base stringByAppendingString:@"/api/health"]], nil);
  NSString* minimum = XiaotuUpdateJSONString(health, @"min_supported_version");
  NSString* current = [NSString stringWithUTF8String:xiaotu::current_product_version()];
  if (minimum.length == 0) {
    [self respond:@{@"blocked" : @NO, @"current" : current ?: @""} completion:completion];
    return;
  }
  xiaotu::ProductVersion currentVersion{};
  xiaotu::ProductVersion requiredVersion{};
  const BOOL blocked =
      xiaotu::parse_product_version(current.UTF8String, currentVersion) &&
      xiaotu::parse_product_version(minimum.UTF8String, requiredVersion) &&
      xiaotu::compare_product_version(currentVersion, requiredVersion) < 0;
  [self respond:@{
    @"blocked" : @(blocked),
    @"minimum" : minimum,
    @"current" : current ?: @"",
  }
      completion:completion];
}

// 按引擎 next_check_epoch 武装一次性定时器；必须在 self.queue 上调用。
- (void)armTimerOnQueue {
  self.timerToken += 1;
  const NSUInteger token = self.timerToken;
  if (!self.running || self.manifestURL.length == 0) return;
  // 自动检查关闭时不武装任何定时器；手动检查仍可走 checkNow。
  if (!XiaotuUpdateAutoCheckEnabled()) return;
  nlohmann::json s = [self engineStatus];
  const double delay =
      static_cast<double>(XiaotuUpdateJInt64(s, "next_check_epoch")) - XiaotuUpdateNowEpoch();
  const int64_t nanoseconds = static_cast<int64_t>(MAX(1.0, delay) * NSEC_PER_SEC);
  __weak XiaotuUpdater* weakSelf = self;
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, nanoseconds), self.queue, ^{
    XiaotuUpdater* strongSelf = weakSelf;
    if (strongSelf == nil || token != strongSelf.timerToken) return;
    [strongSelf checkIfDue];
    [strongSelf armTimerOnQueue];
  });
}

// 到期自动检查：间隔/退避门槛由引擎内部把关（check(false) 未到期直接返回）。
// 必须在 self.queue 上调用。Sparkle 不做后台自查：下载与安装只在用户显式点
// 「安装更新」时由 Sparkle 触发。
- (void)checkIfDue {
  if (!self.running || self.manifestURL.length == 0 || !XiaotuUpdateAutoCheckEnabled()) return;
  if (!_engine->check(false)) return;
  nlohmann::json s = [self engineStatus];
  if (XiaotuUpdateJString(s, "state") == xiaotu::host::kCodeUpdateAvailable) {
    xiaotu::log_info("更新：发现新版本 " + XiaotuUpdateJString(s, "version"));
  }
}

@end
