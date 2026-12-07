#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "document_types.h"
#include "xiaotu/db.h"
#include "xiaotu/document.h"

namespace xiaotu::document_internal::document_writer {

std::int64_t document_count(Conn& conn);
bool find_doc_by_request(Conn& conn, const std::string& request_id, std::int64_t& id,
                         std::string& doc_no, std::int64_t& version);
void insert_header(Conn& conn, std::int64_t id, const std::string& doc_no,
                   std::string_view doc_type, PartnerKind partner_kind, const DocInput& input,
                   std::int64_t warehouse_id, const ValidatedDoc& validated, bool approved,
                   std::string_view order_status);
std::vector<std::int64_t> insert_lines(Conn& conn, std::int64_t doc_id,
                                       std::vector<DocLineInput>& lines, bool cost_adjust);
void bump_header_version(Conn& conn, std::int64_t doc_id);

} // namespace xiaotu::document_internal::document_writer
