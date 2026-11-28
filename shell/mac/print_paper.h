#pragma once

// 打印纸型的纯计算部分已上移到 shell/common/host_contract.h，与 Windows 壳共享。
// 这里保留原有 xiaotu::mac_print 命名空间，避免改动 webview.mm 与既有测试。

#include "../common/host_contract.h"

namespace xiaotu::mac_print {

using host::finite_in_range;
using host::kMaxPaperMm;
using host::kMinPaperMm;
using host::kMmToPoint;
using host::make_paper_spec;
using host::PaperFailure;
using host::PaperSpec;

}  // namespace xiaotu::mac_print
