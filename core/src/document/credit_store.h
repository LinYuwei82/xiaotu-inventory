#pragma once

#include <cstdint>

#include "xiaotu/db.h"

namespace xiaotu::document_internal::credit_store {

std::int64_t credit_limit_for_partner(Conn& conn, std::int64_t partner_id, bool& found);
std::int64_t credit_limit_for_customer(Conn& conn, std::int64_t customer_id, bool& found);
std::int64_t merged_open_ar_ap_cents(Conn& conn, std::int64_t seed_partner_id);

} // namespace xiaotu::document_internal::credit_store
