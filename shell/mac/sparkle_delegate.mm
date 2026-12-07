#import "updater_internal.h"

#if XIAOTU_HAS_SPARKLE

@implementation XiaotuUpdater (SparkleDelegate)

// MARK: - SPUUpdaterDelegate — 拦截 Sparkle 默认弹窗
//
// 壳层有两条独立更新链路：自研 manifest_v2 与 Sparkle。若让 Sparkle 显示默认
// 「已是最新」弹窗，会与自研链路的「发现新版本」UI 打架。注册 delegate 后，
// 下面三个回调让 Sparkle 不显示这些状态弹窗；它只负责下载、验签和安装。

// Sparkle 检查后没发现新版本 → 拦截默认"已是最新"弹窗。
- (void)updater:(SPUUpdater*)updater didNotFindUpdate:(NSError* _Nullable)error {
  (void)updater;
  (void)error;
}

// 用户在 Sparkle 默认面板里取消检查 → 静默忽略。
- (void)updaterUserDidCancel:(SPUUpdater*)updater error:(NSError* _Nullable)error {
  (void)updater;
  (void)error;
}

// Sparkle 完成一次检查循环（无论结果）→ 拦截结束时的状态弹窗。
- (void)updater:(SPUUpdater*)updater
    didFinishUpdateCycleForUpdate:(SPUStandardUpdaterController*)updaterController
                            error:(NSError* _Nullable)error {
  (void)updater;
  (void)updaterController;
  (void)error;
}

@end

#endif
