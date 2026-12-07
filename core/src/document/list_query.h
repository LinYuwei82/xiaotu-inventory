#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/document.h"

namespace xiaotu::document_internal::list_query {

std::vector<DocSummary> load_doc_summaries(Conn& conn, std::string_view doc_type, int limit);
void load_doc_page(Conn& conn, const DocListQuery& query, int page_size, std::int64_t offset,
                   DocListPage& result);

} // namespace xiaotu::document_internal::list_query
