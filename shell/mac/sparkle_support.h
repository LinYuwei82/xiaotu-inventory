#pragma once

#if __has_include(<Sparkle/Sparkle.h>)
#import <Sparkle/Sparkle.h>
#define XIAOTU_HAS_SPARKLE 1
#else
#define XIAOTU_HAS_SPARKLE 0
#endif

// 发布构建不允许退化成「打开 dmg 让用户拖拽」——安装必须由 Sparkle 完成。
#if defined(XIAOTU_RELEASE_BUILD) && !XIAOTU_HAS_SPARKLE
#error "发布构建必须链接 Sparkle.framework：请提供 XIAOTU_SPARKLE_DIR，或使用仓库内 third_party/sparkle"
#endif
