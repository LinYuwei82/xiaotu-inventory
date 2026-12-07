#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/partner_preview.h"

namespace xiaotu::partner_preview_internal {

struct ArchiveRow {
  PartnerPreviewRow row;
  std::int64_t archive_id = 0;
};

struct LedgerAgg {
  std::string key;
  std::string name;
  std::int64_t ar_open = 0;
  std::int64_t ap_open = 0;
  std::int64_t ar_docs = 0;
  std::int64_t ap_docs = 0;
  std::int64_t opening_rows = 0;
};

struct PreviewData {
  std::vector<ArchiveRow> archives;
  std::map<std::string, LedgerAgg> ledger;
  std::map<std::string, std::string> origin_by_key;
};

std::string normalize_name(std::string_view text);
std::string normalize_tax_no(std::string_view text);
std::string normalize_phone(std::string_view text);
PreviewSide side_of_key(std::string_view key);

PreviewData load_preview_data(const Db& db);
PartnerPreviewReport build_report(PreviewData& data);

std::string json_escape(std::string_view text);

}  // namespace xiaotu::partner_preview_internal
