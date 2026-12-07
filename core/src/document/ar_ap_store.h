#pragma once

#include <cstdint>
#include <string>

#include "document_types.h"
#include "xiaotu/db.h"
#include "xiaotu/document.h"

namespace xiaotu::document_internal::ar_ap_store {

void insert_ar_ap_entry(Conn& conn, const DocumentDefinition& definition, const DocInput& input,
                        const ValidatedDoc& validated, std::int64_t doc_id,
                        const std::string& doc_no);
bool find_open_ar_ap_entry(Conn& conn, std::int64_t doc_id, std::int64_t& entry_id,
                           std::int64_t& settled);
void mark_ar_ap_voided(Conn& conn, std::int64_t entry_id);

} // namespace xiaotu::document_internal::ar_ap_store
