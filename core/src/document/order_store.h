#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "document_types.h"
#include "xiaotu/db.h"

namespace xiaotu::document_internal::order_store {

std::vector<OrderLineLink> load_order_links(Conn& conn, std::int64_t doc_id);
void decrease_converted_qty(Conn& conn, std::int64_t order_line_id, std::int64_t qty);
bool line_owner_doc_id(Conn& conn, std::int64_t line_id, std::int64_t& doc_id);
bool find_order_status(Conn& conn, std::int64_t doc_id, std::string& status);
std::int64_t count_unconverted_lines(Conn& conn, std::int64_t order_id);
void update_order_status(Conn& conn, std::int64_t order_id, std::string_view status);
void increment_converted_qty(Conn& conn, std::int64_t order_line_id, std::int64_t qty);
void read_order_header(Conn& conn, std::int64_t order_id, OrderHeaderState& state);
std::vector<OrderLineRow> load_order_lines(Conn& conn, std::int64_t order_id);
void read_close_order_header(Conn& conn, std::int64_t order_id, OrderHeaderState& state);
void confirm_order(Conn& conn, std::int64_t doc_id);
void close_order_status(Conn& conn, std::int64_t doc_id);

} // namespace xiaotu::document_internal::order_store
