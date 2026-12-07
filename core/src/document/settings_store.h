#pragma once

#include "xiaotu/db.h"

namespace xiaotu::document_internal::settings_store {

bool cost_basis_is_net(Conn& conn);
bool allow_negative_stock(Conn& conn);

} // namespace xiaotu::document_internal::settings_store
