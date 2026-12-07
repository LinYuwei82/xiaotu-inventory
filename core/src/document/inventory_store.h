#pragma once

#include <cstdint>
#include <string>

#include "document_types.h"
#include "xiaotu/db.h"

namespace xiaotu::document_internal::inventory_store {

BalanceState read_balance(Conn& conn, std::int64_t warehouse_id, std::int64_t item_id);
void apply_balance_delta(Conn& conn, std::int64_t warehouse_id, std::int64_t item_id,
                         std::int64_t delta_qty, std::int64_t delta_amount);
void write_move(Conn& conn, const std::string& biz_type, std::int64_t doc_id, std::int64_t line_id,
                std::int64_t warehouse_id, std::int64_t item_id, const std::string& biz_time,
                std::int64_t delta_qty, std::int64_t delta_amount);
void ensure_available(Conn& conn, std::int64_t warehouse_id, std::int64_t item_id,
                      std::int64_t need);

} // namespace xiaotu::document_internal::inventory_store
