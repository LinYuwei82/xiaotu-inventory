#include "print_internal.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "xiaotu/error.h"

namespace xiaotu::print_internal {

PrintTemplate template_from_row(const Stmt& stmt) {
  PrintTemplate row;
  row.id = stmt.i64(0);
  row.code = stmt.text(1);
  row.name = stmt.text(2);
  row.target_type = stmt.text(3);
  row.target_key = stmt.text(4);
  row.page_size = stmt.text(5);
  row.orientation = stmt.text(6);
  row.paper_width_mm = static_cast<int>(stmt.i64(7));
  row.paper_height_mm = static_cast<int>(stmt.i64(8));
  row.margin_mm = static_cast<int>(stmt.i64(9));
  row.font_size_pt = static_cast<int>(stmt.i64(10));
  row.header_text = stmt.text(11);
  row.footer_text = stmt.text(12);
  row.show_page_no = stmt.i64(13) != 0;
  row.is_default = stmt.i64(14) != 0;
  row.active = stmt.i64(15) != 0;
  row.version = stmt.i64(16);
  row.created_at = stmt.text(18);
  row.created_by = stmt.text(19);
  row.updated_at = stmt.text(20);
  row.updated_by = stmt.text(21);
  row.paper_kind = stmt.text(22);
  row.scale_mode = stmt.text(23);
  if (row.paper_kind.empty())
    row.paper_kind = "SHEET";
  if (row.scale_mode.empty())
    row.scale_mode = "FIT_WIDTH";
  return row;
}

void load_columns(Conn& conn, PrintTemplate& tmpl) {
  Stmt stmt(conn, "SELECT column_key, position, visible, width_mm, align, font_size_pt, bold"
                  " FROM print_template_column WHERE template_id = ? ORDER BY position;");
  stmt.bind(1, tmpl.id);
  while (stmt.step()) {
    PrintTemplateColumn column;
    column.column_key = stmt.text(0);
    column.position = static_cast<int>(stmt.i64(1));
    column.visible = stmt.i64(2) != 0;
    column.width_mm = static_cast<int>(stmt.i64(3));
    column.align = stmt.text(4);
    column.font_size_pt = static_cast<int>(stmt.i64(5));
    column.bold = stmt.i64(6) != 0;
    tmpl.columns.push_back(std::move(column));
  }
}

// 编码唯一性按全表判断：软删除的记录仍占用唯一索引，提前给出可读错误。
void ensure_code_free(Conn& conn, const std::string& code, std::int64_t exclude_id) {
  Stmt stmt(conn, "SELECT is_deleted FROM print_template WHERE code = ? AND id <> ? LIMIT 1;");
  stmt.bind(1, code).bind(2, exclude_id);
  if (stmt.step()) {
    const bool deleted = stmt.i64(0) != 0;
    throw AppError("DUPLICATE_CODE",
                   deleted ? "编码已被已删除的模板占用：" + code : "模板编码已存在：" + code);
  }
}

void clear_default(Conn& conn, const std::string& target_type, const std::string& target_key,
                   std::int64_t exclude_id) {
  Stmt stmt(conn, "UPDATE print_template SET is_default = 0"
                  " WHERE target_type = ? AND target_key = ? AND is_default = 1 AND id <> ?;");
  stmt.bind(1, target_type).bind(2, target_key).bind(3, exclude_id);
  stmt.run();
}

void bind_template_core(Stmt& stmt, const PrintTemplate& tmpl, int first) {
  stmt.bind(first, tmpl.code)
      .bind(first + 1, tmpl.name)
      .bind(first + 2, tmpl.target_type)
      .bind(first + 3, tmpl.target_key)
      .bind(first + 4, tmpl.page_size)
      .bind(first + 5, tmpl.orientation)
      .bind(first + 6, tmpl.paper_width_mm)
      .bind(first + 7, tmpl.paper_height_mm)
      .bind(first + 8, tmpl.margin_mm)
      .bind(first + 9, tmpl.font_size_pt)
      .bind(first + 10, tmpl.header_text)
      .bind(first + 11, tmpl.footer_text)
      .bind(first + 12, static_cast<std::int64_t>(tmpl.show_page_no ? 1 : 0))
      .bind(first + 13, static_cast<std::int64_t>(tmpl.is_default ? 1 : 0))
      .bind(first + 14, static_cast<std::int64_t>(tmpl.active ? 1 : 0));
}

void bind_paper_options(Stmt& stmt, const PrintTemplate& tmpl, int first) {
  stmt.bind(first, tmpl.paper_kind).bind(first + 1, tmpl.scale_mode);
}

void insert_columns(Conn& conn, std::int64_t template_id,
                    const std::vector<PrintTemplateColumn>& columns) {
  for (const PrintTemplateColumn& column : columns) {
    Stmt stmt(conn,
              "INSERT INTO print_template_column"
              " (template_id, column_key, position, visible, width_mm, align, font_size_pt, bold)"
              " VALUES (?, ?, ?, ?, ?, ?, ?, ?);");
    stmt.bind(1, template_id)
        .bind(2, column.column_key)
        .bind(3, column.position)
        .bind(4, static_cast<std::int64_t>(column.visible ? 1 : 0))
        .bind(5, column.width_mm)
        .bind(6, column.align)
        .bind(7, column.font_size_pt)
        .bind(8, static_cast<std::int64_t>(column.bold ? 1 : 0))
        .run();
  }
}

bool load_active_template(Conn& conn, std::int64_t id, PrintTemplate& tmpl) {
  Stmt stmt(conn, std::string(kTemplateSelect) + " WHERE id = ? AND is_deleted = 0;");
  stmt.bind(1, id);
  if (!stmt.step())
    return false;
  tmpl = template_from_row(stmt);
  load_columns(conn, tmpl);
  return true;
}

namespace {

bool load_explicit_template(Conn& conn, std::string_view target_type, std::string_view target_key,
                            std::int64_t template_id, PrintTemplate& tmpl) {
  Stmt stmt(conn, std::string(kTemplateSelect) + " WHERE id = ? AND is_deleted = 0 AND status = 1"
                                                 " AND target_type = ? AND target_key = ?;");
  stmt.bind(1, template_id).bind(2, target_type).bind(3, target_key);
  if (!stmt.step())
    return false;
  tmpl = template_from_row(stmt);
  load_columns(conn, tmpl);
  return true;
}

bool load_default_template(Conn& conn, std::string_view target_type, std::string_view target_key,
                           PrintTemplate& tmpl) {
  Stmt stmt(conn, std::string(kTemplateSelect) +
                      " WHERE target_type = ? AND target_key = ?"
                      " AND is_deleted = 0 AND status = 1 AND is_default = 1 LIMIT 1;");
  stmt.bind(1, target_type).bind(2, target_key);
  if (!stmt.step())
    return false;
  tmpl = template_from_row(stmt);
  load_columns(conn, tmpl);
  return true;
}

} // namespace

bool load_resolved_template(Conn& conn, std::string_view target_type, std::string_view target_key,
                            std::int64_t template_id, PrintTemplate& tmpl) {
  if (template_id > 0 && load_explicit_template(conn, target_type, target_key, template_id, tmpl)) {
    return true;
  }
  return load_default_template(conn, target_type, target_key, tmpl);
}

} // namespace xiaotu::print_internal
