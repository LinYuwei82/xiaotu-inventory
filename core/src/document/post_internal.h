#pragma once

// 过账实现 TU 之间共享的流程辅助函数；不对外安装。

#include <cstdint>
#include <string>
#include <vector>

#include "../document_internal.h"

namespace xiaotu::document_internal {

void apply_stock_moves(Conn& conn, const DocumentDefinition& definition, std::int64_t doc_id,
                       std::int64_t warehouse_id, std::int64_t target_warehouse_id,
                       const std::string& biz_time, const std::vector<DocLineInput>& lines,
                       const std::vector<std::int64_t>& line_ids);

void create_ar_ap_entry(Conn& conn, const DocumentDefinition& definition, const DocInput& input,
                        const ValidatedDoc& validated, std::int64_t doc_id,
                        const std::string& doc_no);
void void_ar_ap_entry(Conn& conn, std::int64_t doc_id);
void release_order_conversions(Conn& conn, std::int64_t doc_id);

} // namespace xiaotu::document_internal
