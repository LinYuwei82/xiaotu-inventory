#include "partner/partner_preview_internal.h"

#include <utility>

namespace xiaotu::partner_preview_internal {
namespace {

void load_customers(Conn& conn, std::vector<ArchiveRow>& archives) {
  Stmt stmt(conn,
            "SELECT id, code, name, COALESCE(tax_no, ''), COALESCE(phone, '')"
            " FROM customer c WHERE c.is_deleted = 0"
            " AND NOT EXISTS (SELECT 1 FROM partner p"
            "                 WHERE p.id = c.id AND p.merged_into <> 0)"
            " ORDER BY code;");
  while (stmt.step()) {
    ArchiveRow row;
    row.archive_id = stmt.i64(0);
    row.row.side = PreviewSide::Customer;
    row.row.code = stmt.text(1);
    row.row.name = stmt.text(2);
    row.row.tax_no = stmt.text(3);
    row.row.phone = stmt.text(4);
    row.row.partner_key = "C:" + std::to_string(row.archive_id);
    archives.push_back(std::move(row));
  }
}

void load_suppliers(Conn& conn, std::vector<ArchiveRow>& archives) {
  Stmt stmt(conn,
            "SELECT id, code, name, COALESCE(tax_no, ''), COALESCE(phone, '')"
            " FROM supplier s WHERE s.is_deleted = 0"
            " AND NOT EXISTS (SELECT 1 FROM partner_legacy_map m"
            "                 JOIN partner p ON p.id = m.partner_id"
            "                 WHERE m.side = 'supplier' AND m.legacy_id = s.id"
            "                   AND p.merged_into <> 0)"
            " ORDER BY code;");
  while (stmt.step()) {
    ArchiveRow row;
    row.archive_id = stmt.i64(0);
    row.row.side = PreviewSide::Supplier;
    row.row.code = stmt.text(1);
    row.row.name = stmt.text(2);
    row.row.tax_no = stmt.text(3);
    row.row.phone = stmt.text(4);
    row.row.partner_key = "S:" + std::to_string(row.archive_id);
    archives.push_back(std::move(row));
  }
}

void load_ledger(Conn& conn, std::map<std::string, LedgerAgg>& ledger) {
  Stmt stmt(conn,
            "SELECT partner_key, partner_name,"
            " SUM(CASE WHEN direction = 1 AND status <> 'VOIDED'"
            "          THEN amount_cents - settled_cents ELSE 0 END),"
            " SUM(CASE WHEN direction = -1 AND status <> 'VOIDED'"
            "          THEN amount_cents - settled_cents ELSE 0 END),"
            " COUNT(DISTINCT CASE WHEN direction = 1 AND doc_id > 0 THEN doc_id END),"
            " COUNT(DISTINCT CASE WHEN direction = -1 AND doc_id > 0 THEN doc_id END),"
            " SUM(CASE WHEN doc_id = 0 THEN 1 ELSE 0 END)"
            " FROM ar_ap_entry GROUP BY partner_key, partner_name;");
  while (stmt.step()) {
    LedgerAgg agg;
    agg.key = stmt.text(0);
    agg.name = stmt.text(1);
    agg.ar_open = stmt.i64(2);
    agg.ap_open = stmt.i64(3);
    agg.ar_docs = stmt.i64(4);
    agg.ap_docs = stmt.i64(5);
    agg.opening_rows = stmt.i64(6);
    ledger[agg.key] = agg;
  }
}

void load_origins(Conn& conn, std::map<std::string, std::string>& origin_by_key) {
  // 来源标记：档案键与 P: 键都映射到 partner.origin，供归并时区分业务补建与手工记录。
  Stmt stmt(conn,
            "SELECT 'C:' || c.id, COALESCE(p.origin, '')"
            " FROM customer c LEFT JOIN partner p ON p.id = c.id"
            " UNION ALL"
            " SELECT 'S:' || m.legacy_id, COALESCE(p.origin, '')"
            " FROM partner_legacy_map m JOIN partner p ON p.id = m.partner_id"
            " UNION ALL"
            " SELECT 'P:' || p.id, p.origin FROM partner p;");
  while (stmt.step()) origin_by_key[stmt.text(0)] = stmt.text(1);
}

}  // namespace

PreviewData load_preview_data(const Db& db) {
  PreviewData data;
  db.read([&](Conn& conn) {
    load_customers(conn, data.archives);
    load_suppliers(conn, data.archives);
    load_ledger(conn, data.ledger);
    load_origins(conn, data.origin_by_key);
  });
  return data;
}

}  // namespace xiaotu::partner_preview_internal
