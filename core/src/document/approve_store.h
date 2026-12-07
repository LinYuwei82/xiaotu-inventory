#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "document_types.h"
#include "xiaotu/db.h"
#include "xiaotu/document.h"

namespace xiaotu::document_internal::approve_store {

void read_approve_header(Conn& conn, std::int64_t doc_id, DocHeaderState& state);
std::vector<std::int64_t> load_lines_for_approve(Conn& conn, std::int64_t doc_id,
                                                 std::vector<DocLineInput>& lines);
void approve_header(Conn& conn, std::int64_t doc_id, const ValidatedDoc& validated,
                    std::string_view approved_at, std::string_view approved_by,
                    std::int64_t expected_version);

} // namespace xiaotu::document_internal::approve_store
