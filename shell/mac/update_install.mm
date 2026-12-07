#import "updater_internal.h"

#include "xiaotu/update.h"

@implementation XiaotuUpdater (UpdateInstallActions)

- (void)installUpdateWithCompletion:(void (^)(NSDictionary<NSString*, id>* result))completion {
  // 从 dmg / 下载目录直接启动时，系统把 app 挂在只读路径，Sparkle 无法替换。
  if (XiaotuUpdateAppIsTranslocated()) {
    [self respond:@{
      @"ok" : @NO,
      @"code" : XiaotuUpdateCode(xiaotu::host::kCodeTranslocated),
      @"message" : @"当前程序从只读位置运行（例如直接打开 dmg），"
                   @"请先把「小兔进销存」拖入「应用程序」并从那里启动，再执行更新。",
    }
        completion:completion];
    return;
  }
  nlohmann::json status = [self engineStatus];
#if XIAOTU_HAS_SPARKLE
  if (![self hasPendingSparkleUpdate:status]) {
    [self respond:@{
      @"ok" : @NO,
      @"code" : XiaotuUpdateCode(xiaotu::host::kCodeNoPendingUpdate),
      @"message" : @"没有待安装的版本",
    }
        completion:completion];
    return;
  }
  // 脚本消息在主线程派发；控制器也只在主线程创建。
  // Sparkle 负责下载、appcast EdDSA 验签、原子替换 .app 并自动重启；
  // 自研层只做「有没有新版本 / 灰度 / 强制」判定。
  dispatch_async(dispatch_get_main_queue(), ^{
    [[[self sparkleController] updater] checkForUpdates];
  });
  [self respond:@{
    @"ok" : @YES,
    @"code" : XiaotuUpdateCode(xiaotu::host::kCodeStarted),
  }
      completion:completion];
#else
  // dev 构建（未链接 Sparkle）没有自动安装能力，前端按失败文案提示手动下载。
  (void)status;
  [self respond:@{
    @"ok" : @NO,
    @"code" : XiaotuUpdateCode(xiaotu::host::kCodeUnavailable),
    @"message" : @"当前构建没有可用的自动安装（未链接 Sparkle），请手动下载安装",
  }
      completion:completion];
#endif
}

@end

#if XIAOTU_HAS_SPARKLE
@implementation XiaotuUpdater (SparkleInstall)

- (BOOL)hasPendingSparkleUpdate:(const nlohmann::json&)s {
  const std::string pendingVer = XiaotuUpdateJString(s, "version");
  // 引擎安装判定口径：v2 macOS 清单带构建号；无待装版本直接返回。
  return !pendingVer.empty() &&
         xiaotu::is_update_newer(pendingVer, XiaotuUpdateJInt64(s, "build"),
                                 xiaotu::current_product_version(),
                                 XiaotuUpdateCurrentBuild());
}

@end
#endif
