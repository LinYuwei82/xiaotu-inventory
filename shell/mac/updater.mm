// 小兔进销存 macOS 壳更新桥。
// 状态机、清单判定、跳过/冷却/退避全部在 core/update_engine；这些文件只提供
// 平台端口、定时调度、启动版本握手与 Sparkle 安装旁路。

#import "updater_internal.h"

#include "xiaotu/update.h"
#include "xiaotu/log.h"
#include "update_recovery_cleanup.h"

@implementation XiaotuUpdater

+ (instancetype)shared {
  static XiaotuUpdater* instance = nil;
  static dispatch_once_t once;
  dispatch_once(&once, ^{
    instance = [[XiaotuUpdater alloc] init];
  });
  return instance;
}

- (instancetype)init {
  self = [super init];
  if (self != nil) {
    _queue = dispatch_queue_create("com.simem.xiaotu.update", DISPATCH_QUEUE_SERIAL);
    _channel = @"stable";
    // 开关默认开启：registerDefaults 只影响「从未写过」的键，用户改过就保留用户值。
    [[NSUserDefaults standardUserDefaults]
        registerDefaults:@{XiaotuUpdateAutoCheckKey : @YES}];
    XiaotuCleanLegacyUpdateDirsOnce();
    _store = XiaotuMakeMacStore();
    _transport = XiaotuMakeMacTransport();
    _clock = XiaotuMakeMacClock();
    xiaotu::UpdateEngine::Deps deps;
    deps.transport = _transport.get();
    deps.clock = _clock.get();
    deps.store = _store.get();
    _engine.reset(new xiaotu::UpdateEngine(deps, XiaotuMakeEngineConfig()));
    // 恢复引擎状态：含崩溃恢复与「已装覆盖残留 pending」清理。
    _engine->load();
  }
  return self;
}

- (nlohmann::json)engineStatus {
  if (_engine == nullptr) return nlohmann::json::object();
  nlohmann::json j = _engine->status();
  if (j.is_discarded() || !j.is_object()) return nlohmann::json::object();
  return j;
}

- (void)respond:(NSDictionary*)result
     completion:(void (^)(NSDictionary<NSString*, id>* result))completion {
  dispatch_async(dispatch_get_main_queue(), ^{
    completion(result);
  });
}

- (void)startWithManifestURL:(NSString*)manifestURL
                  healthBase:(NSString*)healthBase
                     channel:(NSString*)channel {
  @synchronized(self) {
    // 轻量握手只依赖 health，即使未配置清单也要保留。
    self.healthBase = healthBase;
    self.channel = channel.length > 0 ? channel : @"stable";
    if (manifestURL.length == 0) {
      xiaotu::log_info("更新：未配置清单地址，自动检查关闭");
      return;
    }
    if (self.running) return;
    self.running = YES;
    self.manifestURL = manifestURL;
    _engine->configure(manifestURL.UTF8String, self.channel.UTF8String);
  }
  dispatch_async(self.queue, ^{
    [self checkIfDue];
    [self armTimerOnQueue];
  });
  // Info.plist 中 SUEnableAutomaticChecks=false：定时检查只由本类负责，
  // 避免 Sparkle 与本类形成双份检查/提示。
}

// 只处理 auto_check；prefetch / ack_prefetch_notice 等旧键忽略。
- (void)setOptions:(id)options
        completion:(void (^)(NSDictionary<NSString*, id>* result))completion {
  NSDictionary* body = [options isKindOfClass:[NSDictionary class]] ? options : @{};
  id autoValue = body[@"auto_check"];
  if (autoValue != nil && ![autoValue isKindOfClass:[NSNumber class]]) {
    [self respond:@{
      @"ok" : @NO,
      @"code" : XiaotuUpdateCode(xiaotu::host::kCodeInvalidArgument),
      @"status" : [self status],
    }
        completion:completion];
    return;
  }
  if (autoValue != nil) {
    [[NSUserDefaults standardUserDefaults] setBool:[autoValue boolValue]
                                             forKey:XiaotuUpdateAutoCheckKey];
  }
  _engine->set_options(true, XiaotuUpdateAutoCheckEnabled());
  dispatch_async(self.queue, ^{
    if (autoValue != nil) [self applyAutoCheckOption:[autoValue boolValue]];
    [self respond:@{
      @"ok" : @YES,
      @"code" : XiaotuUpdateCode(xiaotu::host::kCodeUpdated),
      @"status" : [self status],
    }
        completion:completion];
  });
}

- (void)applyAutoCheckOption:(BOOL)enabled {
  if (enabled) {
    [self checkIfDue];
  } else {
    // 递增令牌作废已武装的定时器；手动检查不受影响。
    self.timerToken += 1;
  }
}

#if XIAOTU_HAS_SPARKLE
- (SPUStandardUpdaterController*)sparkleController {
  if (_sparkleController == nil) {
    _sparkleController =
        [[SPUStandardUpdaterController alloc] initWithStartingUpdater:YES
                                                    updaterDelegate:self
                                                 userDriverDelegate:nil];
  }
  return _sparkleController;
}
#endif

- (NSDictionary<NSString*, id>*)status {
  // 以引擎统一 status_json 为底，壳只补 mac 扩展键；
  // 前端 normalizeUpdateStatus 负责归一成内部形状。
  nlohmann::json s = [self engineStatus];
  NSMutableDictionary<NSString*, id>* out = [NSMutableDictionary dictionary];
  const std::string text = s.dump();
  NSData* data = [NSData dataWithBytes:text.data() length:text.size()];
  id base = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
  if ([base isKindOfClass:[NSDictionary class]]) [out addEntriesFromDictionary:base];
  // enabled 维持旧语义：配置了清单地址即启用（引擎的 enabled 是总开关位）。
  out[@"enabled"] = @(self.manifestURL.length > 0);
  out[@"channel"] = self.channel ?: @"stable";
  // 引擎不再携带 prefetch；mac 无自研预下载（安装走 Sparkle），恒为 false。
  out[@"prefetch"] = @NO;
#if XIAOTU_HAS_SPARKLE
  // 安装引擎：sparkle 表示下载与替换都由 Sparkle 完成，前端隐藏自研下载入口。
  out[@"install_engine"] = @"sparkle";
#else
  out[@"install_engine"] = @"package";
#endif
  return out;
}

@end
