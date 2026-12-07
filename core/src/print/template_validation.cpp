#include "print_internal.h"

#include <cstddef>
#include <initializer_list>
#include <set>
#include <string>
#include <string_view>

#include "xiaotu/error.h"

namespace xiaotu::print_internal {
namespace {

void require(bool condition, const std::string& message) {
  if (!condition)
    throw AppError("INVALID_INPUT", message);
}

bool one_of(std::string_view value, std::initializer_list<std::string_view> allowed) {
  for (const std::string_view candidate : allowed) {
    if (value == candidate)
      return true;
  }
  return false;
}

bool in_range(int value, int minimum, int maximum) {
  return value >= minimum && value <= maximum;
}

int codepoint_count(std::string_view text) {
  int count = 0;
  for (const unsigned char ch : text) {
    if ((ch & 0xC0) != 0x80)
      ++count;
  }
  return count;
}

void validate_paper(const PrintTemplate& tmpl) {
  require(one_of(tmpl.page_size, {"A4", "A5", "CUSTOM"}), "纸张只能是 A4、A5 或自定义");
  require(one_of(tmpl.orientation, {"PORTRAIT", "LANDSCAPE"}), "纸张方向只能是纵向或横向");
  require(tmpl.page_size != "CUSTOM" || (tmpl.paper_width_mm > 0 && tmpl.paper_height_mm > 0),
          "自定义纸张必须填写宽高");
  require(in_range(tmpl.paper_width_mm, 0, 1000) && in_range(tmpl.paper_height_mm, 0, 1000),
          "纸张宽高需在 0-1000mm 之间");
  require(in_range(tmpl.margin_mm, 0, 50), "页边距需在 0-50mm 之间");
  require(one_of(tmpl.paper_kind, {"SHEET", "CONTINUOUS"}), "纸张类型只能是单页纸或连续纸");
  require(one_of(tmpl.scale_mode, {"FIT_WIDTH", "ORIGINAL"}),
          "缩放方式只能是按纸宽自适应或原始尺寸");
}

void validate_header(const PrintTemplate& tmpl) {
  require(!tmpl.code.empty(), "模板编码不能为空");
  require(!tmpl.name.empty(), "模板名称不能为空");
  validate_paper(tmpl);
  require(in_range(tmpl.font_size_pt, 6, 24), "字号需在 6-24pt 之间");
  require(codepoint_count(tmpl.header_text) <= 500 && codepoint_count(tmpl.footer_text) <= 500,
          "页眉页脚不能超过 500 个字符");
  require(!tmpl.columns.empty(), "模板至少需要配置一列");
}

void resolve_alignment(PrintTemplateColumn& column, const PrintColumnDef& def) {
  if (column.align.empty())
    column.align = def.align;
  require(one_of(column.align, {"LEFT", "CENTER", "RIGHT"}), "列对齐只能是左对齐、居中或右对齐");
}

void validate_column(PrintTemplateColumn& column, const PrintTargetDef& target,
                     std::set<std::string>& seen) {
  const PrintColumnDef* def = find_print_column(target, column.column_key);
  if (def == nullptr)
    throw AppError("INVALID_INPUT", "打印目标不包含列：" + column.column_key);
  if (!seen.insert(column.column_key).second) {
    throw AppError("INVALID_INPUT", "列重复：" + column.column_key);
  }
  require(in_range(column.width_mm, 0, 500), "列宽需在 0-500mm 之间");
  resolve_alignment(column, *def);
  require(column.font_size_pt == 0 || in_range(column.font_size_pt, 6, 24),
          "列字号需为 0 或 6-24pt");
}

void validate_columns(PrintTemplate& tmpl, const PrintTargetDef& target) {
  std::set<std::string> seen;
  for (std::size_t i = 0; i < tmpl.columns.size(); ++i) {
    PrintTemplateColumn& column = tmpl.columns[i];
    validate_column(column, target, seen);
    column.position = static_cast<int>(i) + 1;
  }
}

} // namespace

const PrintTargetDef& validate_template(PrintTemplate& tmpl) {
  const PrintTargetDef* target = find_print_target(tmpl.target_type, tmpl.target_key);
  if (target == nullptr) {
    throw AppError("INVALID_INPUT", "未知的打印目标：" + tmpl.target_type + "/" + tmpl.target_key);
  }
  validate_header(tmpl);
  validate_columns(tmpl, *target);
  return *target;
}

} // namespace xiaotu::print_internal
