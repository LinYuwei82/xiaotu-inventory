#pragma once

// 报表服务内部共享：按业务域拆分的 report_service_*.cpp 共用的取数辅助与常量。
// 仅供 core/src 内部使用，不对外暴露。

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/report_service.h"

namespace xiaotu::report_internal {

// 导出分批取数：每批在独立短读事务内读取，写出时不占用读连接。
extern const std::int64_t kStreamBatchRows;

// 采购报表统一取数：采购入库与采购退货都取已审核单据的明细行。
// 退货行数量、金额取负；单价保持正数（退货单价）。limit <= 0 表示不限行数。
// 回调返回 false 时立即停止；返回 false 表示中途被调用方终止。
PurchaseDetailRow map_purchase_row(Stmt& stmt);

bool for_each_purchase_row(Conn& conn, const ReportFilter& filter, std::int64_t limit,
                           const std::function<bool(const PurchaseDetailRow&)>& sink);

std::vector<PurchaseDetailRow> load_purchase_rows(Conn& conn, const ReportFilter& filter,
                                                  std::int64_t limit);

LedgerDetailRow map_ledger_row(Stmt& stmt);

SalesDetailRow map_sales_row(Stmt& stmt);

// 均价（分/单位）= 净金额 × 10000 ÷ 净数量，整数四舍五入，不进浮点。
std::int64_t avg_price_cents(std::int64_t qty, std::int64_t amount_cents);

// 生成 IN (?, ?, ...) 里的占位符串。
std::string mark_list(std::size_t count);

}  // namespace xiaotu::report_internal
