#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "document_types.h"
#include "xiaotu/db.h"

namespace xiaotu::document_internal::reverse_store {

void read_reverse_header(Conn& conn, std::int64_t doc_id, DocHeaderState& state);
std::vector<LedgerRow> load_ledger_rows(Conn& conn, std::int64_t doc_id,
                                        const std::string& doc_type);
void insert_reverse_ledger(Conn& conn, std::int64_t doc_id, const LedgerRow& row,
                           const std::string& biz_type);
void void_header(Conn& conn, std::int64_t doc_id, std::int64_t expected_version);

} // namespace xiaotu::document_internal::reverse_store
