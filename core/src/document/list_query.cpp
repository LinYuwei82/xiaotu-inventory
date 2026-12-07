// 单据列表：最近 N 条、筛选分页、当前筛选条件下的总数与金额合计。

#include "list_query.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/error.h"

namespace xiaotu::document_internal::list_query {
namespace {

// LIKE 模糊匹配的转义：关键字里的 %、_ 与反斜杠按字面处理，
// SQL 侧统一带 ESCAPE '\'。
std::string like_escape(std::string_view value) {
  std::string escaped;
  escaped.reserve(value.size() + 8);
  for (const char ch : value) {
    if (ch == '\\' || ch == '%' || ch == '_')
      escaped.push_back('\\');
    escaped.push_back(ch);
  }
  return escaped;
}

// 列表筛选状态别名：前端用 draft / approved / reversed，库内是 DRAFT / APPROVED / VOIDED。
// 返回空串表示不过滤；其余未知值直接拒绝，避免静默返回全量。
std::string status_filter_code(std::string_view status) {
  if (status.empty() || status == "all")
    return {};
  if (status == "draft")
    return "DRAFT";
  if (status == "approved")
    return "APPROVED";
  if (status == "reversed")
    return "VOIDED";
  throw AppError("INVALID_INPUT", "未知单据状态筛选: " + std::string(status));
}

struct SqlBind {
  bool is_text = false;
  std::string text;
  std::int64_t number = 0;
};

struct ListFilters {
  std::string where = " WHERE h.doc_type = ?";
  std::vector<SqlBind> binds{SqlBind{.is_text = true}};
};

void append_date_filter(ListFilters& filters, const DocListQuery& query) {
  if (!query.date_from.empty() && !query.date_to.empty()) {
    filters.where += " AND h.doc_date BETWEEN ? AND ?";
    filters.binds.push_back({.is_text = true, .text = query.date_from});
    filters.binds.push_back({.is_text = true, .text = query.date_to});
  } else if (!query.date_from.empty()) {
    filters.where += " AND h.doc_date >= ?";
    filters.binds.push_back({.is_text = true, .text = query.date_from});
  } else if (!query.date_to.empty()) {
    filters.where += " AND h.doc_date <= ?";
    filters.binds.push_back({.is_text = true, .text = query.date_to});
  }
}

ListFilters build_list_filters(const DocListQuery& query) {
  ListFilters filters;
  filters.binds.front().text = query.doc_type;
  if (!query.keyword.empty()) {
    const std::string pattern = "%" + like_escape(query.keyword) + "%";
    filters.where += " AND (h.doc_no LIKE ? ESCAPE '\\' OR h.customer LIKE ? ESCAPE '\\'"
                     " OR h.salesperson_name LIKE ? ESCAPE '\\' OR h.remark LIKE ? ESCAPE '\\')";
    for (int i = 0; i < 4; ++i) {
      filters.binds.push_back({.is_text = true, .text = pattern});
    }
  }
  append_date_filter(filters, query);
  const std::string status = status_filter_code(query.status);
  if (!status.empty()) {
    filters.where += " AND h.status = ?";
    filters.binds.push_back({.is_text = true, .text = status});
  }
  if (query.amount_min_cents > 0) {
    filters.where += " AND h.total_amount_cents >= ?";
    filters.binds.push_back({.number = query.amount_min_cents});
  }
  if (query.amount_max_cents > 0) {
    filters.where += " AND h.total_amount_cents <= ?";
    filters.binds.push_back({.number = query.amount_max_cents});
  }
  return filters;
}

std::int64_t bind_filters(Stmt& stmt, const std::vector<SqlBind>& binds) {
  std::int64_t index = 1;
  for (const SqlBind& bind : binds) {
    if (bind.is_text) {
      stmt.bind(index++, bind.text);
    } else {
      stmt.bind(index++, bind.number);
    }
  }
  return index;
}

DocSummary read_summary(Stmt& stmt) {
  DocSummary summary;
  summary.id = stmt.i64(0);
  summary.doc_no = stmt.text(1);
  summary.doc_date = stmt.text(2);
  summary.warehouse_name = stmt.text(3);
  summary.customer = stmt.text(4);
  summary.total_qty = stmt.i64(5);
  summary.total_amount_cents = stmt.i64(6);
  summary.status = stmt.text(7);
  summary.order_status = stmt.text(8);
  summary.created_at = stmt.text(9);
  summary.converted_qty = stmt.i64(10);
  summary.biz_category = stmt.text(11);
  summary.salesperson_id = stmt.i64(12);
  summary.salesperson_name = stmt.text(13);
  summary.version = stmt.i64(14);
  summary.remark = stmt.text(15);
  return summary;
}

constexpr std::string_view kSummarySelect =
    "SELECT h.id, h.doc_no, h.doc_date, w.name, h.customer, h.total_qty,"
    " h.total_amount_cents, h.status, h.order_status, h.created_at,"
    " COALESCE((SELECT SUM(converted_qty) FROM doc_line WHERE doc_id = h.id), 0),"
    " h.biz_category, h.salesperson_id, h.salesperson_name, h.version, h.remark"
    " FROM doc_header h JOIN warehouse w ON w.id = h.warehouse_id";

void load_page_totals(Conn& conn, const ListFilters& filters, DocListPage& result) {
  Stmt totals(conn, "SELECT COUNT(*), COALESCE(SUM(h.total_amount_cents), 0)"
                    " FROM doc_header h" +
                        filters.where + ";");
  bind_filters(totals, filters.binds);
  if (totals.step()) {
    result.total_count = totals.i64(0);
    result.total_amount_cents = totals.i64(1);
  }
}

void load_page_rows(Conn& conn, const ListFilters& filters, int page_size, std::int64_t offset,
                    DocListPage& result) {
  Stmt stmt(conn,
            std::string(kSummarySelect) + filters.where + " ORDER BY h.id DESC LIMIT ? OFFSET ?;");
  const std::int64_t next = bind_filters(stmt, filters.binds);
  stmt.bind(next, static_cast<std::int64_t>(page_size)).bind(next + 1, offset);
  while (stmt.step()) {
    result.rows.push_back(read_summary(stmt));
  }
}

} // namespace

std::vector<DocSummary> load_doc_summaries(Conn& conn, std::string_view doc_type, int limit) {
  std::vector<DocSummary> documents;
  Stmt stmt(conn,
            std::string(kSummarySelect) + " WHERE h.doc_type = ? ORDER BY h.id DESC LIMIT ?;");
  stmt.bind(1, doc_type).bind(2, static_cast<std::int64_t>(limit));
  while (stmt.step()) {
    documents.push_back(read_summary(stmt));
  }
  return documents;
}

void load_doc_page(Conn& conn, const DocListQuery& query, int page_size, std::int64_t offset,
                   DocListPage& result) {
  const ListFilters filters = build_list_filters(query);
  load_page_totals(conn, filters, result);
  load_page_rows(conn, filters, page_size, offset, result);
}

} // namespace xiaotu::document_internal::list_query
