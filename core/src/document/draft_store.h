#pragma once

#include <cstdint>

#include "document_types.h"
#include "xiaotu/db.h"
#include "xiaotu/document.h"

namespace xiaotu::document_internal::draft_store {

void read_draft_header(Conn& conn, std::int64_t doc_id, DocHeaderState& state);
void read_delete_draft_header(Conn& conn, std::int64_t doc_id, DocHeaderState& state);
void update_draft_header(Conn& conn, std::int64_t doc_id, const DocInput& input,
                         const ValidatedDoc& validated, PartnerKind partner_kind);
void delete_doc_lines(Conn& conn, std::int64_t doc_id);
void delete_header_guarded(Conn& conn, std::int64_t doc_id, std::int64_t expected_version);
void delete_header(Conn& conn, std::int64_t doc_id);

} // namespace xiaotu::document_internal::draft_store
