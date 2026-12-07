#pragma once

#import "updater.h"

#import "sparkle_support.h"
#import "update_platform.h"

#include "../common/host_contract.h"

NS_ASSUME_NONNULL_BEGIN

#if XIAOTU_HAS_SPARKLE
@interface XiaotuUpdater () <SPUUpdaterDelegate>
#else
@interface XiaotuUpdater ()
#endif
{
  std::unique_ptr<xiaotu::IStore> _store;
  std::unique_ptr<xiaotu::ITransport> _transport;
  std::unique_ptr<xiaotu::IClock> _clock;
  std::unique_ptr<xiaotu::UpdateEngine> _engine;
}
@property(nonatomic, strong) dispatch_queue_t queue;
@property(nonatomic, copy, nullable) NSString* manifestURL;
@property(nonatomic, copy, nullable) NSString* healthBase;
@property(nonatomic, copy) NSString* channel;
@property(nonatomic, assign) BOOL running;
// 递增令牌用于作废旧定时器；只在 self.queue 上读写。
@property(nonatomic, assign) NSUInteger timerToken;
#if XIAOTU_HAS_SPARKLE
// 必须持有，否则控制器释放后 Sparkle 的后续下载/安装会中断。只在主线程访问。
@property(nonatomic, strong, nullable) SPUStandardUpdaterController* sparkleController;
#endif

- (nlohmann::json)engineStatus;
- (void)respond:(NSDictionary*)result
     completion:(void (^)(NSDictionary<NSString*, id>* result))completion;
- (void)applyAutoCheckOption:(BOOL)enabled;

@end

@interface XiaotuUpdater (UpdateManualChecks)
- (void)runManualCheckAndRespond:
    (void (^)(NSDictionary<NSString*, id>* result))completion;
@end

@interface XiaotuUpdater (UpdateScheduling)
- (void)armTimerOnQueue;
- (void)checkIfDue;
- (void)performMinimumVersionCheck:(NSString*)base
                        completion:(void (^)(NSDictionary<NSString*, id>* result))completion;
@end

#if XIAOTU_HAS_SPARKLE
@interface XiaotuUpdater (SparkleInstall)
- (BOOL)hasPendingSparkleUpdate:(const nlohmann::json&)status;
@end
#endif

NS_ASSUME_NONNULL_END
