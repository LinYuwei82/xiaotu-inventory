#pragma once

#include <cstdint>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/document.h"

namespace xiaotu::document_internal::detail_query {

void load_detail_header(Conn& conn, std::int64_t doc_id, DocDetail& detail);
void load_detail_lines(Conn& conn, std::int64_t doc_id, std::vector<DocLineInput>& lines);

} // namespace xiaotu::document_internal::detail_query
