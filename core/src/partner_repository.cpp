#include "partner_internal.h"

#include <string>
#include <utility>
#include <vector>

#include "xiaotu/db.h"

namespace xiaotu {
namespace {

constexpr const char* kLogColumns =
    "id, target_partner_id, target_code, target_name, target_is_customer,"
    " target_is_supplier, target_snapshot, source_ids, sources_snapshot, moved_maps,"
    " source_keys, ledger_mark, settlement_mark, actor, created_at, can_undo,"
    " undo_reason, undone_at, undone_by";

PartnerMergeLogRow read_log(const Stmt& stmt) {
  PartnerMergeLogRow row;
  row.id = stmt.i64(0);
  row.target_id = stmt.i64(1);
  row.target_code = stmt.text(2);
  row.target_name = stmt.text(3);
  row.target_is_customer = stmt.i64(4);
  row.target_is_supplier = stmt.i64(5);
  row.target_snapshot = stmt.text(6);
  row.source_ids = stmt.text(7);
  row.sources_snapshot = stmt.text(8);
  row.moved_maps = stmt.text(9);
  row.source_keys = stmt.text(10);
  row.ledger_mark = stmt.i64(11);
  row.settlement_mark = stmt.i64(12);
  row.actor = stmt.text(13);
  row.created_at = stmt.text(14);
  row.can_undo = stmt.i64(15) != 0;
  row.undo_reason = stmt.text(16);
  row.undone_at = stmt.text(17);
  row.undone_by = stmt.text(18);
  return row;
}

std::string in_marks(std::size_t count) {
  std::string marks;
  for (std::size_t i = 0; i < count; ++i) {
    if (i != 0) marks += ", ";
    marks += "?";
  }
  return marks;
}

}  // namespace

bool PartnerRepository::load(Conn& conn, std::int64_t id, PartnerRow& row) {
  Stmt stmt(conn,
            "SELECT id, code, name, is_customer, is_supplier, merged_into, origin, status,"
            " is_deleted FROM partner WHERE id = ?;");
  stmt.bind(1, id);
  if (!stmt.step()) return false;
  row.id = stmt.i64(0);
  row.code = stmt.text(1);
  row.name = stmt.text(2);
  row.is_customer = stmt.i64(3);
  row.is_supplier = stmt.i64(4);
  row.merged_into = stmt.i64(5);
  row.origin = stmt.text(6);
  row.status = stmt.i64(7);
  row.is_deleted = stmt.i64(8);
  return true;
}

std::vector<PartnerRow> PartnerRepository::partners(Conn& conn) {
  std::vector<PartnerRow> rows;
  Stmt stmt(conn,
            "SELECT id, code, name, is_customer, is_supplier, merged_into, origin, status,"
            " is_deleted FROM partner WHERE is_deleted = 0 ORDER BY code;");
  while (stmt.step()) {
    PartnerRow row;
    row.id = stmt.i64(0);
    row.code = stmt.text(1);
    row.name = stmt.text(2);
    row.is_customer = stmt.i64(3);
    row.is_supplier = stmt.i64(4);
    row.merged_into = stmt.i64(5);
    row.origin = stmt.text(6);
    row.status = stmt.i64(7);
    row.is_deleted = stmt.i64(8);
    row.supplier_ids = supplier_legacy_ids(conn, row.id);
    rows.push_back(std::move(row));
  }
  return rows;
}

std::vector<std::int64_t> PartnerRepository::supplier_legacy_ids(Conn& conn,
                                                                 std::int64_t partner_id) {
  std::vector<std::int64_t> ids;
  Stmt maps(conn,
            "SELECT legacy_id FROM partner_legacy_map"
            " WHERE side = 'supplier' AND partner_id = ? ORDER BY legacy_id;");
  maps.bind(1, partner_id);
  while (maps.step()) ids.push_back(maps.i64(0));
  return ids;
}

std::vector<LegacyMapRow> PartnerRepository::legacy_maps(Conn& conn,
                                                         std::int64_t partner_id) {
  std::vector<LegacyMapRow> rows;
  Stmt stmt(conn,
            "SELECT side, legacy_id, partner_id, legacy_code, partner_code"
            " FROM partner_legacy_map WHERE partner_id = ? ORDER BY side, legacy_id;");
  stmt.bind(1, partner_id);
  while (stmt.step()) {
    rows.push_back(LegacyMapRow{.side = stmt.text(0),
                                .legacy_id = stmt.i64(1),
                                .partner_id = stmt.i64(2),
                                .legacy_code = stmt.text(3),
                                .partner_code = stmt.text(4)});
  }
  return rows;
}

std::int64_t PartnerRepository::max_id(Conn& conn, const char* table) {
  Stmt stmt(conn, std::string("SELECT COALESCE(MAX(id), 0) FROM ") + table + ";");
  return stmt.step() ? stmt.i64(0) : 0;
}

std::int64_t PartnerRepository::count_new_since(Conn& conn, const char* table,
                                                std::int64_t mark,
                                                const std::vector<std::string>& keys) {
  if (keys.empty()) return 0;
  Stmt stmt(conn, std::string("SELECT COUNT(*) FROM ") + table + " WHERE id > ? AND partner_key IN (" +
                      in_marks(keys.size()) + ");");
  stmt.bind(1, mark);
  for (std::size_t i = 0; i < keys.size(); ++i) {
    stmt.bind(static_cast<std::int64_t>(i + 2), keys[i]);
  }
  return stmt.step() ? stmt.i64(0) : 0;
}

std::optional<PartnerMergeLogRow> PartnerRepository::load_log(Conn& conn,
                                                              std::int64_t log_id) {
  Stmt stmt(conn, std::string("SELECT ") + kLogColumns +
                      " FROM partner_merge_log WHERE id = ?;");
  stmt.bind(1, log_id);
  if (!stmt.step()) return std::nullopt;
  return read_log(stmt);
}

std::vector<PartnerMergeLogRow> PartnerRepository::logs(Conn& conn, int limit) {
  std::vector<PartnerMergeLogRow> rows;
  Stmt stmt(conn, std::string("SELECT ") + kLogColumns +
                      " FROM partner_merge_log ORDER BY id DESC LIMIT ?;");
  stmt.bind(1, static_cast<std::int64_t>(limit <= 0 ? 50 : limit));
  while (stmt.step()) rows.push_back(read_log(stmt));
  return rows;
}

void PartnerRepository::insert_log(Conn& conn, const PartnerMergeLogRow& row) {
  Stmt insert(conn,
              "INSERT INTO partner_merge_log (id, target_partner_id, target_code,"
              " target_name, target_is_customer, target_is_supplier, target_snapshot,"
              " source_ids, sources_snapshot, moved_maps, source_keys, ledger_mark,"
              " settlement_mark, actor, created_at, can_undo, undo_reason, undone_at,"
              " undone_by) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, '',"
              " '', '');");
  insert.bind(1, row.id)
      .bind(2, row.target_id)
      .bind(3, row.target_code)
      .bind(4, row.target_name)
      .bind(5, row.target_is_customer)
      .bind(6, row.target_is_supplier)
      .bind(7, row.target_snapshot)
      .bind(8, row.source_ids)
      .bind(9, row.sources_snapshot)
      .bind(10, row.moved_maps)
      .bind(11, row.source_keys)
      .bind(12, row.ledger_mark)
      .bind(13, row.settlement_mark)
      .bind(14, row.actor)
      .bind(15, row.created_at)
      .bind(16, static_cast<std::int64_t>(row.can_undo ? 1 : 0))
      .run();
}

void PartnerRepository::close_log(Conn& conn, std::int64_t log_id,
                                  std::string_view reason, std::string_view at,
                                  std::string_view by) {
  Stmt update(conn,
              "UPDATE partner_merge_log SET can_undo = 0, undo_reason = ?, undone_at = ?,"
              " undone_by = ? WHERE id = ?;");
  update.bind(1, std::string(reason))
      .bind(2, std::string(at))
      .bind(3, std::string(by))
      .bind(4, log_id)
      .run();
}

void PartnerRepository::mark_merged(Conn& conn, std::int64_t id, std::int64_t target_id,
                                    std::string_view at, std::string_view by) {
  Stmt update(conn,
              "UPDATE partner SET merged_into = ?, updated_at = ?, updated_by = ?"
              " WHERE id = ? AND merged_into = 0;");
  update.bind(1, target_id)
      .bind(2, std::string(at))
      .bind(3, std::string(by))
      .bind(4, id)
      .run();
}

void PartnerRepository::clear_merged(Conn& conn, std::int64_t id, std::int64_t target_id,
                                     std::string_view at, std::string_view by) {
  Stmt update(conn,
              "UPDATE partner SET merged_into = 0, updated_at = ?, updated_by = ?"
              " WHERE id = ? AND merged_into = ?;");
  update.bind(1, std::string(at))
      .bind(2, std::string(by))
      .bind(3, id)
      .bind(4, target_id)
      .run();
}

void PartnerRepository::set_roles(Conn& conn, std::int64_t id, bool is_customer,
                                  bool is_supplier, std::string_view at,
                                  std::string_view by) {
  Stmt update(conn,
              "UPDATE partner SET is_customer = ?, is_supplier = ?, updated_at = ?,"
              " updated_by = ? WHERE id = ?;");
  update.bind(1, static_cast<std::int64_t>(is_customer ? 1 : 0))
      .bind(2, static_cast<std::int64_t>(is_supplier ? 1 : 0))
      .bind(3, std::string(at))
      .bind(4, std::string(by))
      .bind(5, id)
      .run();
}

}  // namespace xiaotu
