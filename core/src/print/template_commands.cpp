#include "print_internal.h"

#include <cstdint>
#include <string>

#include "xiaotu/audit.h"
#include "xiaotu/crud.h"
#include "xiaotu/edition.h"
#include "xiaotu/error.h"

namespace xiaotu {
namespace {

void check_create_quota(Conn& conn) {
  std::int64_t current = 0;
  Stmt count(conn, "SELECT COUNT(*) FROM print_template WHERE is_deleted = 0;");
  if (count.step())
    current = count.i64(0);
  EditionPolicy::instance().check_quota("max_print_templates", current, 1);
}

void insert_template_row(Conn& conn, const PrintTemplate& tmpl, const AuditStamp& stamp) {
  Stmt stmt(conn, "INSERT INTO print_template"
                  " (code, name, target_type, target_key, page_size, orientation,"
                  "  paper_width_mm, paper_height_mm, margin_mm, font_size_pt,"
                  "  header_text, footer_text, show_page_no, is_default, status, version,"
                  "  is_deleted, created_at, created_by, updated_at, updated_by,"
                  "  paper_kind, scale_mode)"
                  " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 1, 0, ?, ?, ?, ?, ?, ?);");
  print_internal::bind_template_core(stmt, tmpl);
  stmt.bind(16, stamp.at).bind(17, stamp.by).bind(18, stamp.at).bind(19, stamp.by);
  print_internal::bind_paper_options(stmt, tmpl, 20);
  stmt.run();
}

void update_template_row(Conn& conn, std::int64_t id, const PrintTemplate& tmpl,
                         const AuditStamp& stamp) {
  Stmt stmt(conn, "UPDATE print_template SET code = ?, name = ?, target_type = ?, target_key = ?,"
                  " page_size = ?, orientation = ?, paper_width_mm = ?, paper_height_mm = ?,"
                  " margin_mm = ?, font_size_pt = ?, header_text = ?, footer_text = ?,"
                  " show_page_no = ?, is_default = ?, status = ?, version = version + 1,"
                  " updated_at = ?, updated_by = ?, paper_kind = ?, scale_mode = ?"
                  " WHERE id = ? AND version = ? AND is_deleted = 0;");
  print_internal::bind_template_core(stmt, tmpl);
  stmt.bind(16, stamp.at).bind(17, stamp.by);
  print_internal::bind_paper_options(stmt, tmpl, 18);
  stmt.bind(20, id).bind(21, tmpl.version).run();
  if (conn.changes() != 0)
    return;

  Stmt check(conn, "SELECT 1 FROM print_template WHERE id = ? AND is_deleted = 0;");
  check.bind(1, id);
  if (!check.step())
    throw AppError("NOT_FOUND", "打印模板不存在或已删除");
  throw AppError("VERSION_CONFLICT", "模板已被其他人修改，请刷新后重试");
}

void replace_columns(Conn& conn, std::int64_t id, const std::vector<PrintTemplateColumn>& columns) {
  Stmt remove_columns(conn, "DELETE FROM print_template_column WHERE template_id = ?;");
  remove_columns.bind(1, id).run();
  print_internal::insert_columns(conn, id, columns);
}

std::string template_code(Conn& conn, std::int64_t id) {
  Stmt stmt(conn, "SELECT code FROM print_template WHERE id = ? AND is_deleted = 0;");
  stmt.bind(1, id);
  return stmt.step() ? stmt.text(0) : std::string{};
}

} // namespace

PrintTemplate PrintTemplateService::create(const PrintTemplate& input) {
  PrintTemplate tmpl = input;
  print_internal::validate_template(tmpl);
  const AuditStamp stamp = audit_stamp();
  db_.write([&](Conn& conn) {
    print_internal::ensure_code_free(conn, tmpl.code, 0);
    check_create_quota(conn);
    if (tmpl.is_default) {
      print_internal::clear_default(conn, tmpl.target_type, tmpl.target_key, 0);
    }
    insert_template_row(conn, tmpl, stamp);
    tmpl.id = conn.last_insert_id();
    tmpl.version = 1;
    print_internal::insert_columns(conn, tmpl.id, tmpl.columns);
    audit_write(conn, "create", "print_template", tmpl.id, tmpl.code);
  });
  tmpl.created_at = stamp.at;
  tmpl.created_by = stamp.by;
  tmpl.updated_at = stamp.at;
  tmpl.updated_by = stamp.by;
  return tmpl;
}

PrintTemplate PrintTemplateService::update(std::int64_t id, const PrintTemplate& input) {
  get(id); // 不存在或已删除直接 404，避免把版本冲突误报成存在性错误。
  PrintTemplate tmpl = input;
  print_internal::validate_template(tmpl);
  const AuditStamp stamp = audit_stamp();
  db_.write([&](Conn& conn) {
    print_internal::ensure_code_free(conn, tmpl.code, id);
    if (tmpl.is_default) {
      print_internal::clear_default(conn, tmpl.target_type, tmpl.target_key, id);
    }
    update_template_row(conn, id, tmpl, stamp);
    replace_columns(conn, id, tmpl.columns);
    audit_write(conn, "update", "print_template", id, tmpl.code);
  });
  return get(id);
}

void PrintTemplateService::remove(std::int64_t id) {
  db_.write([&](Conn& conn) {
    const std::string code = template_code(conn, id);
    Stmt stmt(conn, "UPDATE print_template SET is_default = 0 WHERE id = ? AND is_deleted = 0;");
    stmt.bind(1, id).run();
    soft_delete(conn, "print_template", id);
    audit_write(conn, "delete", "print_template", id, code);
  });
}

PrintTemplate PrintTemplateService::set_default(std::int64_t id) {
  const PrintTemplate current = get(id);
  const AuditStamp stamp = audit_stamp();
  db_.write([&](Conn& conn) {
    print_internal::clear_default(conn, current.target_type, current.target_key, id);
    Stmt stmt(conn, "UPDATE print_template SET is_default = 1, version = version + 1,"
                    " updated_at = ?, updated_by = ? WHERE id = ? AND is_deleted = 0;");
    stmt.bind(1, stamp.at).bind(2, stamp.by).bind(3, id).run();
    audit_write(conn, "update", "print_template", id, current.code, "设为默认模板");
  });
  return get(id);
}

} // namespace xiaotu
