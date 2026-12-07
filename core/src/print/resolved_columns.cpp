#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "xiaotu/print_template.h"

namespace xiaotu {

PrintTemplate builtin_print_template(std::string_view target_type, std::string_view target_key) {
  PrintTemplate tmpl;
  tmpl.code = "builtin:" + std::string(target_type) + "/" + std::string(target_key);
  tmpl.target_type = std::string(target_type);
  tmpl.target_key = std::string(target_key);
  tmpl.version = 0;
  const PrintTargetDef* target = find_print_target(target_type, target_key);
  if (target == nullptr) {
    tmpl.name = "通用表格";
    return tmpl;
  }
  tmpl.name = target->name + "（内置默认）";
  int position = 0;
  for (const PrintColumnDef& def : target->columns) {
    PrintTemplateColumn column;
    column.column_key = def.key;
    column.position = ++position;
    column.visible = true;
    column.width_mm = def.width_mm;
    column.align = def.align;
    tmpl.columns.push_back(std::move(column));
  }
  return tmpl;
}

std::vector<PrintRenderColumn> resolved_print_columns(const PrintTemplate& tmpl) {
  std::vector<PrintRenderColumn> result;
  const PrintTargetDef* target = find_print_target(tmpl.target_type, tmpl.target_key);
  if (target == nullptr)
    return result;

  std::vector<PrintTemplateColumn> columns = tmpl.columns;
  std::sort(columns.begin(), columns.end(),
            [](const PrintTemplateColumn& left, const PrintTemplateColumn& right) {
              return left.position < right.position;
            });
  for (const PrintTemplateColumn& column : columns) {
    if (!column.visible)
      continue;
    const PrintColumnDef* def = find_print_column(*target, column.column_key);
    if (def == nullptr)
      continue;
    PrintRenderColumn render;
    render.def = *def;
    render.width_mm = column.width_mm;
    render.align = column.align.empty() ? def->align : column.align;
    render.font_size_pt = column.font_size_pt;
    render.bold = column.bold;
    result.push_back(std::move(render));
  }
  return result;
}

} // namespace xiaotu
