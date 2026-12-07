#include "xiaotu/partner_preview.h"

#include <string_view>

#include "partner/partner_preview_internal.h"

namespace xiaotu {

std::string_view preview_side_label(PreviewSide side) {
  switch (side) {
    case PreviewSide::Customer: return "客户";
    case PreviewSide::Supplier: return "供应商";
    case PreviewSide::Partner: return "往来单位";
    case PreviewSide::LedgerOnly: return "无档案流水";
  }
  return "未知";
}

std::string_view preview_match_label(PreviewMatch match) {
  switch (match) {
    case PreviewMatch::TaxNo: return "税号相同";
    case PreviewMatch::NamePhone: return "名称+电话相同";
    case PreviewMatch::NameOnly: return "仅名称相同";
  }
  return "未知";
}

PartnerPreviewReport partner_merge_preview(const Db& db) {
  auto data = partner_preview_internal::load_preview_data(db);
  return partner_preview_internal::build_report(data);
}

}  // namespace xiaotu
