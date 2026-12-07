#include "print_internal.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "xiaotu/error.h"

namespace xiaotu {

std::vector<PrintTemplate> PrintTemplateService::list(std::string_view target_type,
                                                      std::string_view target_key) const {
  std::vector<PrintTemplate> rows;
  db_.read([&](Conn& conn) {
    std::string sql = std::string(print_internal::kTemplateSelect) + " WHERE is_deleted = 0";
    if (!target_type.empty())
      sql += " AND target_type = ?";
    if (!target_key.empty())
      sql += " AND target_key = ?";
    sql += " ORDER BY target_type, target_key, is_default DESC, id;";
    {
      Stmt stmt(conn, sql);
      std::int64_t index = 1;
      if (!target_type.empty())
        stmt.bind(index++, target_type);
      if (!target_key.empty())
        stmt.bind(index++, target_key);
      while (stmt.step())
        rows.push_back(print_internal::template_from_row(stmt));
    }
    for (PrintTemplate& row : rows)
      print_internal::load_columns(conn, row);
  });
  return rows;
}

PrintTemplate PrintTemplateService::get(std::int64_t id) const {
  PrintTemplate tmpl;
  bool found = false;
  db_.read([&](Conn& conn) { found = print_internal::load_active_template(conn, id, tmpl); });
  if (!found)
    throw AppError("NOT_FOUND", "打印模板不存在或已删除");
  return tmpl;
}

PrintTemplate PrintTemplateService::resolve(std::string_view target_type,
                                            std::string_view target_key,
                                            std::int64_t template_id) const {
  PrintTemplate tmpl;
  bool found = false;
  db_.read([&](Conn& conn) {
    found =
        print_internal::load_resolved_template(conn, target_type, target_key, template_id, tmpl);
  });
  if (found)
    return tmpl;
  return builtin_print_template(target_type, target_key);
}

} // namespace xiaotu
