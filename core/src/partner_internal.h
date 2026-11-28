#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/partner_merge.h"

namespace xiaotu {

// partner_legacy_map 一行，用于合并日志快照。
struct LegacyMapRow {
  std::string side;
  std::int64_t legacy_id = 0;
  std::int64_t partner_id = 0;
  std::string legacy_code;
  std::string partner_code;
};

// 客户/供应商合并仓储：本模块所有 SQL 的唯一出口。全部为无状态静态方法，
// 调用方必须传入当前事务的 Conn。撤销判定等业务规则留在服务层。
struct PartnerRepository {
  static bool load(Conn& conn, std::int64_t id, PartnerRow& row);
  static std::vector<PartnerRow> partners(Conn& conn);
  static std::vector<std::int64_t> supplier_legacy_ids(Conn& conn,
                                                       std::int64_t partner_id);
  static std::vector<LegacyMapRow> legacy_maps(Conn& conn, std::int64_t partner_id);

  static std::int64_t max_id(Conn& conn, const char* table);
  static std::int64_t count_new_since(Conn& conn, const char* table, std::int64_t mark,
                                      const std::vector<std::string>& keys);

  static std::optional<PartnerMergeLogRow> load_log(Conn& conn, std::int64_t log_id);
  static std::vector<PartnerMergeLogRow> logs(Conn& conn, int limit);
  static void insert_log(Conn& conn, const PartnerMergeLogRow& row);
  static void close_log(Conn& conn, std::int64_t log_id, std::string_view reason,
                        std::string_view at, std::string_view by);

  static void mark_merged(Conn& conn, std::int64_t id, std::int64_t target_id,
                          std::string_view at, std::string_view by);
  static void clear_merged(Conn& conn, std::int64_t id, std::int64_t target_id,
                           std::string_view at, std::string_view by);
  static void set_roles(Conn& conn, std::int64_t id, bool is_customer, bool is_supplier,
                        std::string_view at, std::string_view by);
};

}  // namespace xiaotu
