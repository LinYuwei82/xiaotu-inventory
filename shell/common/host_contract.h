#pragma once

// 宿主壳共享契约：macOS（WKWebView）与 Windows（WebView2）两个壳与前端、
// core 之间的字符串与轻量结构只在这里声明一份，避免两边各写一份后漂移。
//
// 约束：不引入任何平台头或第三方依赖，纯 C++ 头文件；平台代码按需包含。

#include <algorithm>
#include <cmath>
#include <string>

namespace xiaotu::host {

// ---- 更新桥返回码（前端按 code 分支，两个壳必须完全一致）----
inline constexpr const char* kCodeStarted = "STARTED";
inline constexpr const char* kCodeUpdated = "UPDATED";
inline constexpr const char* kCodeUpdateAvailable = "UPDATE_AVAILABLE";
inline constexpr const char* kCodeNoPendingUpdate = "NO_PENDING_UPDATE";
inline constexpr const char* kCodeChecked = "CHECKED";
inline constexpr const char* kCodeCheckFailed = "CHECK_FAILED";
inline constexpr const char* kCodeNotConfigured = "NOT_CONFIGURED";
inline constexpr const char* kCodeTranslocated = "TRANSLOCATED";
inline constexpr const char* kCodeUnavailable = "UNAVAILABLE";
inline constexpr const char* kCodeInvalidArgument = "INVALID_ARGUMENT";
inline constexpr const char* kCodeManual = "MANUAL";
inline constexpr const char* kCodeEngineStateEmpty = "ENGINE_STATE_EMPTY";
inline constexpr const char* kCodeEngineStateInvalid = "ENGINE_STATE_INVALID";
inline constexpr const char* kCodeOpenFailed = "OPEN_FAILED";

// relayup 交接失败（含整树预检 READONLY / USER_FILES）回给前端的失败详情：
// RELAYUP_<code>[:message]。前端只按 OPEN_FAILED 提示手动更新，不解析前缀，
// 但日志与文案要能看到具体预检原因。
inline std::string relayup_failure_detail(const std::string& code, const std::string& message) {
  std::string detail = std::string("RELAYUP_") + code;
  if (!message.empty()) detail += ":" + message;
  return detail;
}

// ---- 更新状态存储（各平台沿用既有位置，键名在这里统一）----
// macOS：NSUserDefaults 单键存引擎 JSON；自动检查开关单独一键。
inline constexpr const char* kMacEngineStateKey = "XiaotuUpdateEngineState";
inline constexpr const char* kMacAutoCheckKey = "XiaotuAutoCheckEnabled";
// Windows：%LOCALAPPDATA%\\com.simem.xiaotu\\ 下的文件。
inline constexpr const char* kWinAppDirName = "com.simem.xiaotu";
inline constexpr const char* kWinUpdaterStateFile = "updater_win.json";
// 壳自管下载器的进度持久化（引擎收缩后下载编排归壳，进度独立落盘）。
inline constexpr const char* kWinUpdaterDownloadFile = "updater_download.json";

// ---- 打印纸型 ----
// 打印纸型的纯计算部分：与 Cocoa / Win32 解耦，便于在 C++ 测试里直接断言
// mm→pt 与参数校验；平台壳只负责把界面参数转成入参、把结果写回打印信息。
//
// 方向不在这里推断：模板的 layout.orientation 是唯一事实来源，调用方显式传入。
// 自定义纸 241×140 配 PORTRAIT 时它就是纵向，不能因为宽 > 高被改判横向。
constexpr double kMmToPoint = 72.0 / 25.4;
constexpr double kMinPaperMm = 10.0;    // 小于 10 mm 基本不可能是有效纸张
constexpr double kMaxPaperMm = 2000.0;  // 超过 2 m 视为参数错误

struct PaperSpec {
  double width_pt = 0;
  double height_pt = 0;
  double margin_pt = 0;
  bool landscape = false;  // 由 layout.orientation 显式给出，不从宽高推断
};

struct PaperFailure {
  std::string code;
  std::string message;
};

inline bool finite_in_range(double mm) {
  return std::isfinite(mm) && mm >= kMinPaperMm && mm <= kMaxPaperMm;
}

// 校验并换算纸型。landscape 由调用方按模板方向传入；宽高保持 layout 给出的
// 物理尺寸（横向时上游已互换），这里只做范围校验与 mm→pt。
inline bool make_paper_spec(double width_mm, double height_mm, double margin_mm,
                            bool landscape, PaperSpec& spec, PaperFailure& failure) {
  if (!finite_in_range(width_mm) || !finite_in_range(height_mm)) {
    failure.code = "PAPER_SIZE_INVALID";
    failure.message = "纸张宽高必须在 10–2000 mm 之间。";
    return false;
  }
  if (!std::isfinite(margin_mm) || margin_mm < 0 || margin_mm * 2 >= std::min(width_mm, height_mm)) {
    failure.code = "PAPER_MARGIN_INVALID";
    failure.message = "页边距必须为非负数，且小于纸张短边的一半。";
    return false;
  }
  spec.width_pt = width_mm * kMmToPoint;
  spec.height_pt = height_mm * kMmToPoint;
  spec.margin_pt = margin_mm * kMmToPoint;
  spec.landscape = landscape;
  return true;
}

}  // namespace xiaotu::host
