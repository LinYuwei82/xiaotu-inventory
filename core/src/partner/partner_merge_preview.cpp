#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "partner/partner_preview_internal.h"

namespace xiaotu::partner_preview_internal {
namespace {

void fill_ledger_values(const LedgerAgg& agg, PartnerPreviewRow& row) {
  row.ar_open_cents = agg.ar_open;
  row.ap_open_cents = agg.ap_open;
  row.ar_docs = agg.ar_docs;
  row.ap_docs = agg.ap_docs;
  row.opening_rows = agg.opening_rows;
}

PartnerPreviewRow make_ledger_row(const LedgerAgg& agg,
                                  const std::map<std::string, std::string>& origins) {
  PartnerPreviewRow row;
  row.side = side_of_key(agg.key);
  row.name = agg.name;
  row.partner_key = agg.key;
  const auto origin = origins.find(agg.key);
  if (origin != origins.end()) row.origin = origin->second;
  fill_ledger_values(agg, row);
  return row;
}

void prepare_archives(PreviewData& data) {
  for (auto& archive : data.archives) {
    const auto origin = data.origin_by_key.find(archive.row.partner_key);
    if (origin != data.origin_by_key.end()) archive.row.origin = origin->second;
    const auto ledger = data.ledger.find(archive.row.partner_key);
    if (ledger == data.ledger.end()) continue;
    fill_ledger_values(ledger->second, archive.row);
  }
}

class CandidateGroups {
 public:
  CandidateGroups(PartnerPreviewReport& report, std::vector<ArchiveRow>& archives)
      : report_(report), archives_(archives), group_of_(archives.size(), -1) {}

  void by_tax_no() {
    std::map<std::string, std::vector<std::size_t>> by_tax;
    for (std::size_t i = 0; i < archives_.size(); ++i) {
      const std::string tax = normalize_tax_no(archives_[i].row.tax_no);
      if (!tax.empty()) by_tax[tax].push_back(i);
    }
    for (const auto& [tax, members] : by_tax) {
      if (members.size() >= 2) add(PreviewMatch::TaxNo, tax, members);
    }
  }

  void by_name_phone() {
    std::map<std::string, std::vector<std::size_t>> by_phone;
    for (std::size_t i = 0; i < archives_.size(); ++i) {
      if (group_of_[i] >= 0) continue;
      const std::string name = normalize_name(archives_[i].row.name);
      const std::string phone = normalize_phone(archives_[i].row.phone);
      if (!name.empty() && !phone.empty()) by_phone[name + '\x1f' + phone].push_back(i);
    }
    for (const auto& [key, members] : by_phone) {
      if (members.size() < 2) continue;
      const std::string value = normalize_name(archives_[members.front()].row.name) + " / " +
                                normalize_phone(archives_[members.front()].row.phone);
      add(PreviewMatch::NamePhone, value, members);
    }
  }

  void by_name_only() {
    std::map<std::string, std::vector<std::size_t>> by_name;
    for (std::size_t i = 0; i < archives_.size(); ++i) {
      if (group_of_[i] >= 0) continue;
      const std::string name = normalize_name(archives_[i].row.name);
      if (!name.empty()) by_name[name].push_back(i);
    }
    for (const auto& [name, members] : by_name) {
      if (members.size() >= 2) add(PreviewMatch::NameOnly, name, members);
    }
  }

  void attach_orphans(std::map<std::string, LedgerAgg>& orphan_ledger,
                      const std::map<std::string, std::string>& origins) {
    for (const auto& [key, agg] : orphan_ledger) attach_orphan(agg, origins);
  }

  void summarize() {
    for (auto& group : report_.groups) {
      std::set<std::string> keys;
      for (const auto& row : group.rows) {
        if (!row.partner_key.empty()) keys.insert(row.partner_key);
        if (row.side == PreviewSide::Customer || row.side == PreviewSide::Supplier) {
          ++report_.group_records;
        }
      }
      group.keys_conflict = keys.size() >= 2;
      if (group.match == PreviewMatch::TaxNo) {
        ++report_.high_count;
      } else if (group.match == PreviewMatch::NamePhone) {
        ++report_.medium_count;
      } else {
        ++report_.name_only_count;
      }
    }
  }

 private:
  void add(PreviewMatch match, std::string value,
           const std::vector<std::size_t>& members) {
    PartnerPreviewGroup group;
    group.match = match;
    group.match_value = std::move(value);
    const int group_index = static_cast<int>(report_.groups.size());
    for (const std::size_t index : members) {
      group.rows.push_back(archives_[index].row);
      group_of_[index] = group_index;
    }
    report_.groups.push_back(std::move(group));
  }

  std::vector<std::size_t> same_name_archives(const std::string& norm,
                                               std::set<int>& groups) const {
    std::vector<std::size_t> matches;
    for (std::size_t i = 0; i < archives_.size(); ++i) {
      if (normalize_name(archives_[i].row.name) != norm) continue;
      matches.push_back(i);
      if (group_of_[i] >= 0) groups.insert(group_of_[i]);
    }
    return matches;
  }

  void attach_orphan(const LedgerAgg& agg,
                     const std::map<std::string, std::string>& origins) {
    const std::string norm = normalize_name(agg.name);
    if (norm.empty()) return;
    std::set<int> groups;
    const std::vector<std::size_t> matches = same_name_archives(norm, groups);
    PartnerPreviewRow row = make_ledger_row(agg, origins);
    if (matches.size() == 1) {
      const std::size_t index = matches.front();
      if (group_of_[index] >= 0) {
        report_.groups[static_cast<std::size_t>(group_of_[index])].rows.push_back(row);
      } else {
        add(PreviewMatch::NameOnly, norm, matches);
        report_.groups.back().rows.push_back(row);
      }
    } else if (!matches.empty() && groups.size() == 1) {
      report_.groups[static_cast<std::size_t>(*groups.begin())].rows.push_back(row);
    } else if (!matches.empty() && groups.empty()) {
      add(PreviewMatch::NameOnly, norm, matches);
      report_.groups.back().rows.push_back(row);
    }
    // 命中多个组时不强行并入，交给多 key 清单呈现。
  }

  PartnerPreviewReport& report_;
  std::vector<ArchiveRow>& archives_;
  std::vector<int> group_of_;
};

void build_multi_key_units(PartnerPreviewReport& report, const PreviewData& data) {
  std::map<std::string, std::vector<const LedgerAgg*>> by_name;
  for (const auto& [key, agg] : data.ledger) {
    const std::string norm = normalize_name(agg.name);
    if (!norm.empty()) by_name[norm].push_back(&agg);
  }
  for (const auto& [norm, aggs] : by_name) {
    std::set<std::string> keys;
    for (const LedgerAgg* agg : aggs) keys.insert(agg->key);
    if (keys.size() < 2) continue;
    PartnerMultiKeyUnit unit;
    unit.name = aggs.front()->name;
    for (const LedgerAgg* agg : aggs) unit.keys.push_back(make_ledger_row(*agg, data.origin_by_key));
    std::sort(unit.keys.begin(), unit.keys.end(),
              [](const PartnerPreviewRow& left, const PartnerPreviewRow& right) {
                return left.partner_key < right.partner_key;
              });
    report.multi_key_units.push_back(std::move(unit));
  }
}

}  // namespace

PartnerPreviewReport build_report(PreviewData& data) {
  PartnerPreviewReport report;
  prepare_archives(data);
  report.customer_total = static_cast<std::int64_t>(std::count_if(
      data.archives.begin(), data.archives.end(),
      [](const ArchiveRow& row) { return row.row.side == PreviewSide::Customer; }));
  report.supplier_total = static_cast<std::int64_t>(data.archives.size()) - report.customer_total;
  report.ledger_key_total = static_cast<std::int64_t>(data.ledger.size());

  std::map<std::string, LedgerAgg> orphan_ledger = data.ledger;
  for (const auto& archive : data.archives) orphan_ledger.erase(archive.row.partner_key);

  CandidateGroups groups(report, data.archives);
  groups.by_tax_no();
  groups.by_name_phone();
  groups.by_name_only();
  groups.attach_orphans(orphan_ledger, data.origin_by_key);
  groups.summarize();
  build_multi_key_units(report, data);
  return report;
}

}  // namespace xiaotu::partner_preview_internal
