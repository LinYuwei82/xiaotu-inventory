#import "print_bridge.h"

#include "print_paper.h"

namespace {

void SetPaperFailure(NSString** failure, NSString* message) {
  if (failure != NULL) *failure = message;
}

BOOL ValidatePaper(NSDictionary* paper, NSString** failure) {
  if (![paper isKindOfClass:[NSDictionary class]]) {
    SetPaperFailure(failure, @"打印参数格式错误，已取消打印。");
    return NO;
  }
  const BOOL hasNumbers = [paper[@"width_mm"] isKindOfClass:[NSNumber class]] &&
                          [paper[@"height_mm"] isKindOfClass:[NSNumber class]] &&
                          [paper[@"margin_mm"] isKindOfClass:[NSNumber class]];
  if (!hasNumbers) {
    SetPaperFailure(failure, @"缺少纸型参数（宽 / 高 / 页边距），已取消打印。");
    return NO;
  }
  return YES;
}

void ConfigurePrintInfo(NSPrintInfo* info, const xiaotu::mac_print::PaperSpec& spec) {
  // plan_print_layout 已把模板方向算进最终宽高；NSPrintInfo 的 paperSize 按纵向记，
  // 页面方向另由 orientation 决定。这里只按最终页面翻译页框，不再回头读模板方向，
  // 否则 241×140 配 PORTRAIT 会被 AppKit 规范成 140×241（内容按 241 宽排版后被裁）。
  const bool wide_page = spec.width_pt > spec.height_pt;
  [info setPaperSize:wide_page ? NSMakeSize(spec.height_pt, spec.width_pt)
                               : NSMakeSize(spec.width_pt, spec.height_pt)];
  [info setLeftMargin:spec.margin_pt];
  [info setRightMargin:spec.margin_pt];
  [info setTopMargin:spec.margin_pt];
  [info setBottomMargin:spec.margin_pt];
  [info setOrientation:wide_page ? NSPaperOrientationLandscape
                                 : NSPaperOrientationPortrait];
  // 系统打印默认在纸张页眉打印日期与网页标题（document.title = 「小兔进销存」），
  // 与模板里的「打印时间」重复，且会挤占第一页顶部空间。显式关闭页眉页脚，
  // 让输出只包含模板内容；系统打印与「导出 PDF」共用这份 NSPrintInfo。
  // 模板自己的 company_name / header_text 属于业务抬头，不受此开关影响。
  [[info dictionary] setObject:@NO forKey:NSPrintHeaderAndFooter];
  // WKWebView 的打印排版按 90 dpi 换算 CSS 像素（1 CSS px = 0.8pt），比 CSS 规范的
  // 96 dpi（1 px = 0.75pt）大 96/90 ≈ 1.067 倍。补偿必须放在前端 CSS 层
  // （web/app.js 的 MAC_PRINT_ZOOM）：内容正好占满可打印宽度时，WebKit 会先做一次
  // shrink-to-fit；若这里再用 scalingFactor 压一次，净效果会比模板小 6.25%
  // （实测 A4 表体 10pt → 9.37pt、标题 16pt → 15pt、100mm 标尺 → 93.75mm）。
  // 因此 scalingFactor 固定 1.0，物理尺寸由 CSS zoom 与受限视图宽度共同保证。
  [info setScalingFactor:1.0];
  // 套打与自定义纸不接受系统居中，否则位置会随纸宽漂移。
  [info setHorizontallyCentered:NO];
  [info setVerticallyCentered:NO];
}

}  // namespace

// 把模板纸张与边距落到 NSPrintInfo：PDF 的 MediaBox 与真实打印纸一致。
// 连续纸（针式）同样是精确尺寸 + 模板边距，不做额外缩放，保证套打位置不漂。
BOOL XiaotuApplyPaper(NSPrintInfo* info, NSDictionary* paper, NSString** failure) {
  if (info == nil) {
    if (failure != NULL) *failure = @"打印初始化失败（NSPrintInfo 不可用）。";
    return NO;
  }
  if (paper == nil) return YES;
  if (!ValidatePaper(paper, failure)) return NO;

  // 模板方向只从 layout.orientation 读，不从宽高推断；它随后由 plan_print_layout
  // 折算进最终宽高，这里只负责把方向原样带进纸型计算。
  const bool landscape = [paper[@"orientation"] isKindOfClass:[NSString class]] &&
                         [paper[@"orientation"] isEqualToString:@"LANDSCAPE"];
  xiaotu::mac_print::PaperSpec spec;
  xiaotu::mac_print::PaperFailure error;
  if (!xiaotu::mac_print::make_paper_spec([paper[@"width_mm"] doubleValue],
                                          [paper[@"height_mm"] doubleValue],
                                          [paper[@"margin_mm"] doubleValue], landscape, spec,
                                          error)) {
    if (failure != NULL) *failure = [NSString stringWithUTF8String:error.message.c_str()];
    return NO;
  }
  ConfigurePrintInfo(info, spec);
  return YES;
}
