#pragma once

#include <cstdint>
#include <string>

#include "xiaotu/db.h"

namespace xiaotu::document_internal::archive_store {

bool warehouse_active(Conn& conn, std::int64_t warehouse_id);
void item_code_name(Conn& conn, std::int64_t item_id, std::string& code, std::string& name);
bool employee_name(Conn& conn, std::int64_t employee_id, std::string& name);
bool archive_name(Conn& conn, bool customer, std::int64_t archive_id, std::string& name);
bool item_active(Conn& conn, std::int64_t item_id);
bool item_unit_decimals(Conn& conn, std::int64_t item_id, std::string& unit, int& decimals);
std::int64_t item_default_tax_rate(Conn& conn, std::int64_t item_id);

} // namespace xiaotu::document_internal::archive_store
