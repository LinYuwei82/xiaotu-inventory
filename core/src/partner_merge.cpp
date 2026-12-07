#include "xiaotu/partner_merge.h"

#include "xiaotu/db.h"

#include <algorithm>
#include <exception>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "partner_internal.h"
#include "xiaotu/audit.h"
#include "xiaotu/error.h"

namespace xiaotu {
namespace {

std::string json_escape(std::string_view text) {
  std::string out;
  out.reserve(text.size() + 8);
  for (const char ch : text) {
    switch (ch) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default: out.push_back(ch);
    }
  }
  return out;
}

std::string snapshot_json(const PartnerRow& row) {
  std::ostringstream out;
  out << "{\"id\":" << row.id << ",\"code\":\"" << json_escape(row.code) << "\",\"name\":\""
      << json_escape(row.name) << "\",\"is_customer\":" << row.is_customer
      << ",\"is_supplier\":" << row.is_supplier << ",\"merged_into\":" << row.merged_into
      << ",\"origin\":\"" << json_escape(row.origin) << "\",\"status\":" << row.status
      << ",\"is_deleted\":" << row.is_deleted << "}";
  return out.str();
}

std::vector<std::string> source_keys_of(Conn& conn, const PartnerRow& row) {
  std::vector<std::string> keys;
  keys.push_back("P:" + std::to_string(row.id));
  if (row.is_customer != 0) keys.push_back("C:" + std::to_string(row.id));
  for (const std::int64_t legacy_id : PartnerRepository::supplier_legacy_ids(conn, row.id)) {
    keys.push_back("S:" + std::to_string(legacy_id));
  }
  return keys;
}

std::string keys_json(const std::vector<std::string>& keys) {
  std::string out = "[";
  for (std::size_t i = 0; i < keys.size(); ++i) {
    if (i != 0) out += ",";
    out += "\"" + json_escape(keys[i]) + "\"";
  }
  out += "]";
  return out;
}

std::string maps_json(Conn& conn, const std::vector<std::int64_t>& ids) {
  std::string out = "[";
  bool first = true;
  for (const std::int64_t id : ids) {
    for (const LegacyMapRow& map : PartnerRepository::legacy_maps(conn, id)) {
      if (!first) out += ",";
      first = false;
      out += "{\"side\":\"" + json_escape(map.side) + "\",\"legacy_id\":" +
             std::to_string(map.legacy_id) + ",\"partner_id\":" +
             std::to_string(map.partner_id) + ",\"legacy_code\":\"" +
             json_escape(map.legacy_code) + "\",\"partner_code\":\"" +
             json_escape(map.partner_code) + "\"}";
    }
  }
  out += "]";
  return out;
}

std::string join_ids(const std::vector<std::int64_t>& ids) {
  std::string out;
  for (std::size_t i = 0; i < ids.size(); ++i) {
    if (i != 0) out += ",";
    out += std::to_string(ids[i]);
  }
  return out;
}

std::vector<std::int64_t> split_ids(std::string_view text) {
  std::vector<std::int64_t> ids;
  std::size_t start = 0;
  while (start < text.size()) {
    const std::size_t comma = text.find(',', start);
    const std::string_view part =
        text.substr(start, comma == std::string_view::npos ? text.size() - start
                                                           : comma - start);
    if (!part.empty()) {
      try {
        ids.push_back(std::stoll(std::string(part)));
      } catch (const std::exception&) {
        // 脏数据跳过，撤销时按状态校验兜底。
      }
    }
    if (comma == std::string_view::npos) break;
    start = comma + 1;
  }
  return ids;
}

// 日志里的 source_keys 是 JSON 字符串数组，这里只取其中的键文本。
std::vector<std::string> parse_key_json(std::string_view json) {
  std::vector<std::string> keys;
  std::size_t i = 0;
  while ((i = json.find('"', i)) != std::string_view::npos) {
    ++i;
    std::string key;
    while (i < json.size() && json[i] != '"') {
      if (json[i] == '\\' && i + 1 < json.size()) {
        ++i;
        switch (json[i]) {
          case 'n': key.push_back('\n'); break;
          case 'r': key.push_back('\r'); break;
          case 't': key.push_back('\t'); break;
          default: key.push_back(json[i]);
        }
      } else {
        key.push_back(json[i]);
      }
      ++i;
    }
    ++i;
    keys.push_back(std::move(key));
  }
  return keys;
}

// 撤销判定：目标/源档案状态是否仍与合并时一致，以及源档案名下是否有新业务。
std::string blocker_of(Conn& conn, const PartnerMergeLogRow& log) {
  if (!log.undone_at.empty()) {
    return "该合并已于 " + log.undone_at + " 撤销，不能重复撤销";
  }
  PartnerRow target;
  if (!PartnerRepository::load(conn, log.target_id, target) || target.is_deleted != 0) {
    return "保留档案已不存在，无法完整还原";
  }
  if (target.merged_into != 0) {
    return "保留档案已被后续合并到其他单位，请先撤销后续合并";
  }

  const std::vector<std::int64_t> source_ids = split_ids(log.source_ids);
  if (source_ids.empty()) return "合并日志缺少被合并档案，无法撤销";
  for (const std::int64_t id : source_ids) {
    PartnerRow source;
    if (!PartnerRepository::load(conn, id, source) || source.is_deleted != 0) {
      return "被合并档案 #" + std::to_string(id) + " 已不存在，无法完整还原";
    }
    if (source.merged_into != log.target_id) {
      return "被合并档案 #" + std::to_string(id) + " 的合并状态已变化，请先处理后续合并";
    }
  }

  // 合并后新写入源档案名下的业务会与新状态割裂，撤销前必须拦住。
  const std::vector<std::string> keys = parse_key_json(log.source_keys);
  if (!keys.empty()) {
    const std::int64_t ledger =
        PartnerRepository::count_new_since(conn, "ar_ap_entry", log.ledger_mark, keys);
    const std::int64_t settlements =
        PartnerRepository::count_new_since(conn, "settlement", log.settlement_mark, keys);
    if (ledger > 0 || settlements > 0) {
      return "合并后已有新业务写入被合并单位（台账 " + std::to_string(ledger) + " 条、收付款 " +
             std::to_string(settlements) + " 条），撤销会割裂新单据";
    }
  }
  return {};
}

}  // namespace

namespace {

std::vector<std::int64_t> normalized_sources(const std::vector<std::int64_t>& source_ids,
                                             std::int64_t target_id) {
  std::vector<std::int64_t> sources;
  std::set<std::int64_t> seen;
  for (const std::int64_t id : source_ids) {
    if (id <= 0 || id == target_id) continue;
    if (!seen.insert(id).second) continue;
    sources.push_back(id);
  }
  return sources;
}

std::string validate_sources_and_snapshot(Conn& conn,
                                          const std::vector<std::int64_t>& sources,
                                          bool& combined_customer, bool& combined_supplier) {
  std::string sources_snapshot = "[";
  for (std::size_t i = 0; i < sources.size(); ++i) {
    PartnerRow source;
    if (!PartnerRepository::load(conn, sources[i], source) || source.is_deleted != 0) {
      throw AppError("NOT_FOUND", "被合并档案 #" + std::to_string(sources[i]) + " 不存在");
    }
    if (source.merged_into != 0) {
      throw AppError("INVALID_INPUT", "档案「" + source.name + "」已被合并，不能重复合并");
    }
    if (i != 0) sources_snapshot += ",";
    sources_snapshot += snapshot_json(source);
    combined_customer = combined_customer || source.is_customer != 0;
    combined_supplier = combined_supplier || source.is_supplier != 0;
  }
  sources_snapshot += "]";
  return sources_snapshot;
}

// 源档案名下的历史键：撤销判定与日志追溯都用它，合并本身不改这些键。
std::vector<std::string> collect_source_keys(Conn& conn,
                                             const std::vector<std::int64_t>& sources) {
  std::vector<std::string> all_keys;
  for (const std::int64_t id : sources) {
    PartnerRow source;
    PartnerRepository::load(conn, id, source);
    for (auto& key : source_keys_of(conn, source)) all_keys.push_back(std::move(key));
  }
  std::sort(all_keys.begin(), all_keys.end());
  all_keys.erase(std::unique(all_keys.begin(), all_keys.end()), all_keys.end());
  return all_keys;
}

void write_merge(Conn& conn, const PartnerRow& target,
                 const std::vector<std::int64_t>& sources, const std::string& sources_snapshot,
                 const std::vector<std::string>& all_keys, bool combined_customer,
                 bool combined_supplier, std::string_view actor,
                 PartnerMergeOutcome& outcome) {
  const std::string moved_maps = maps_json(conn, sources);
  const std::int64_t ledger_mark = PartnerRepository::max_id(conn, "ar_ap_entry");
  const std::int64_t settlement_mark = PartnerRepository::max_id(conn, "settlement");
  const std::string at = now_text();

  const std::int64_t log_id = PartnerRepository::max_id(conn, "partner_merge_log") + 1;
  PartnerMergeLogRow log;
  log.id = log_id;
  log.target_id = target.id;
  log.target_code = target.code;
  log.target_name = target.name;
  log.target_is_customer = target.is_customer != 0 ? 1 : 0;
  log.target_is_supplier = target.is_supplier != 0 ? 1 : 0;
  log.target_snapshot = snapshot_json(target);
  log.source_ids = join_ids(sources);
  log.sources_snapshot = sources_snapshot;
  log.moved_maps = moved_maps;
  log.source_keys = keys_json(all_keys);
  log.ledger_mark = ledger_mark;
  log.settlement_mark = settlement_mark;
  log.actor = std::string(actor);
  log.created_at = at;
  log.can_undo = true;
  PartnerRepository::insert_log(conn, log);

  for (const std::int64_t id : sources) {
    PartnerRepository::mark_merged(conn, id, target.id, at, actor);
  }
  PartnerRepository::set_roles(conn, target.id, combined_customer, combined_supplier, at, actor);

  const std::string detail =
      "{\"log_id\":" + std::to_string(log_id) + ",\"target_id\":" +
      std::to_string(target.id) + ",\"source_ids\":[" + join_ids(sources) + "]}";
  audit_write_as(conn, actor, "partner_merge", "partner", target.id, target.code, detail);

  outcome.log_id = log_id;
  outcome.target_id = target.id;
  outcome.target_code = target.code;
  outcome.target_name = target.name;
  outcome.source_ids = sources;
}

}  // namespace

PartnerMergeOutcome partner_merge(Db& db, std::int64_t target_id,
                                  const std::vector<std::int64_t>& source_ids,
                                  std::string_view actor) {
  PartnerMergeOutcome outcome;
  db.write([&](Conn& conn) {
    PartnerRow target;
    if (!PartnerRepository::load(conn, target_id, target) || target.is_deleted != 0) {
      throw AppError("NOT_FOUND", "保留档案不存在");
    }
    if (target.merged_into != 0) {
      throw AppError("INVALID_INPUT", "保留档案已被合并，不能作为目标");
    }

    const std::vector<std::int64_t> sources = normalized_sources(source_ids, target_id);
    if (sources.empty()) {
      throw AppError("INVALID_INPUT", "请选择至少一个要合并的档案，且不能与保留档案相同");
    }

    bool combined_customer = target.is_customer != 0;
    bool combined_supplier = target.is_supplier != 0;
    const std::string sources_snapshot =
        validate_sources_and_snapshot(conn, sources, combined_customer, combined_supplier);
    const std::vector<std::string> all_keys = collect_source_keys(conn, sources);
    write_merge(conn, target, sources, sources_snapshot, all_keys, combined_customer,
                combined_supplier, actor, outcome);
  });
  return outcome;
}

std::string partner_merge_undo_blocker(Db& db, std::int64_t log_id) {
  std::string reason;
  db.read([&](Conn& conn) {
    const std::optional<PartnerMergeLogRow> log = PartnerRepository::load_log(conn, log_id);
    if (!log.has_value()) {
      reason = "合并日志不存在";
      return;
    }
    reason = blocker_of(conn, *log);
  });
  return reason;
}

PartnerMergeOutcome partner_merge_undo(Db& db, std::int64_t log_id, std::string_view actor) {
  PartnerMergeOutcome outcome;
  db.write([&](Conn& conn) {
    const std::optional<PartnerMergeLogRow> loaded = PartnerRepository::load_log(conn, log_id);
    if (!loaded.has_value()) {
      throw AppError("NOT_FOUND", "合并日志不存在");
    }
    const PartnerMergeLogRow& log = *loaded;
    const std::string blocker = blocker_of(conn, log);
    if (!blocker.empty()) {
      throw AppError("MERGE_UNDO_BLOCKED", blocker);
    }

    const std::string at = now_text();
    const std::vector<std::int64_t> source_ids = split_ids(log.source_ids);
    for (const std::int64_t id : source_ids) {
      // 只清 merged_into；历史键与 partner_legacy_map 在合并时未改动，天然保持原状。
      PartnerRepository::clear_merged(conn, id, log.target_id, at, actor);
    }
    // 还原保留档案合并前的角色位；合并时只可能把 0 补成 1。
    PartnerRepository::set_roles(conn, log.target_id, log.target_is_customer != 0,
                                 log.target_is_supplier != 0, at, actor);
    // partner_legacy_map 在合并时原样保留，读取时沿 merged_into 走到目标；
    // 撤销清掉 merged_into 后，映射与历史键即回到合并前状态，无需回写。
    PartnerRepository::close_log(conn, log_id, "已撤销", at, actor);

    const std::string detail =
        "{\"log_id\":" + std::to_string(log_id) + ",\"target_id\":" +
        std::to_string(log.target_id) + ",\"source_ids\":[" + join_ids(source_ids) + "]}";
    audit_write_as(conn, actor, "partner_merge_undo", "partner", log.target_id, log.target_code,
                   detail);

    outcome.log_id = log_id;
    outcome.target_id = log.target_id;
    outcome.target_code = log.target_code;
    outcome.target_name = log.target_name;
    outcome.source_ids = source_ids;
  });
  return outcome;
}

std::vector<PartnerMergeLogRow> partner_merge_logs(Db& db, int limit) {
  std::vector<PartnerMergeLogRow> rows;
  db.read([&](Conn& conn) { rows = PartnerRepository::logs(conn, limit); });
  return rows;
}

std::vector<PartnerRow> partner_rows(Db& db) {
  std::vector<PartnerRow> rows;
  db.read([&](Conn& conn) { rows = PartnerRepository::partners(conn); });
  return rows;
}

}  // namespace xiaotu
