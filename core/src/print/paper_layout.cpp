#include <algorithm>
#include <string>
#include <vector>

#include "xiaotu/print_template.h"

namespace xiaotu {
namespace {

struct TableMeasure {
  int width_mm = 0;
  int auto_columns = 0;
};

TableMeasure measure_table(const std::vector<PrintRenderColumn>& columns) {
  TableMeasure measure;
  for (const PrintRenderColumn& column : columns) {
    if (column.width_mm > 0) {
      measure.width_mm += column.width_mm;
    } else {
      ++measure.auto_columns;
      measure.width_mm += 18; // 未配宽度的列按 18mm 估算，仅用于溢出提示。
    }
  }
  return measure;
}

void set_overflow_warning(const PrintTemplate& tmpl, const PrintPaperSize& paper,
                          int printable_width, int table_width, bool fit_width,
                          PrintLayoutPlan& plan) {
  const bool continuous = tmpl.paper_kind == "CONTINUOUS";
  const int landscape_width = std::max(0, paper.height_mm - 2 * tmpl.margin_mm);
  plan.suggest_landscape = landscape_width >= table_width && table_width > printable_width;
  if (!paper.known) {
    plan.warn = "paper_unknown";
    plan.warn_text = "自定义纸张宽高缺失，已按 A4 处理";
    return;
  }
  if (plan.overflow_mm <= 0)
    return;
  if (continuous) {
    plan.warn = "continuous_overflow";
    plan.warn_text = "连续纸固定原始尺寸与套打位置，超出可打印宽度 " +
                     std::to_string(plan.overflow_mm) + "mm，请调整纸宽或精简列；不会自动缩放";
  } else if (!fit_width) {
    plan.warn = "original_overflow";
    plan.warn_text = "原始尺寸超出可打印宽度 " + std::to_string(plan.overflow_mm) +
                     "mm，请改横向或精简列，否则内容会被裁切";
  } else if (fit_width && tmpl.font_size_pt * plan.scale_percent < 700) {
    plan.warn = "font_too_small";
    plan.warn_text = "按纸宽缩放后字号约 " + std::to_string(plan.effective_font_pt) +
                     "pt，低于 7pt 不易阅读，建议改横向或精简列";
  }
}

} // namespace

PrintPaperSize print_paper_size(const PrintTemplate& tmpl) {
  PrintPaperSize size;
  if (tmpl.page_size == "A5") {
    size.width_mm = 148;
    size.height_mm = 210;
  } else if (tmpl.page_size == "CUSTOM") {
    if (tmpl.paper_width_mm > 0 && tmpl.paper_height_mm > 0) {
      size.width_mm = tmpl.paper_width_mm;
      size.height_mm = tmpl.paper_height_mm;
    } else {
      size.known = false;
    }
  }
  if (tmpl.orientation == "LANDSCAPE")
    std::swap(size.width_mm, size.height_mm);
  return size;
}

PrintLayoutPlan plan_print_layout(const PrintTemplate& tmpl,
                                  const std::vector<PrintRenderColumn>& columns) {
  PrintLayoutPlan plan;
  const PrintPaperSize paper = print_paper_size(tmpl);
  const TableMeasure table = measure_table(columns);
  plan.width_mm = paper.width_mm;
  plan.height_mm = paper.height_mm;
  plan.printable_width_mm = std::max(0, paper.width_mm - 2 * tmpl.margin_mm);
  plan.table_width_mm = table.width_mm;
  plan.auto_columns = table.auto_columns;

  const bool continuous = tmpl.paper_kind == "CONTINUOUS";
  const bool fit_width = tmpl.scale_mode == "FIT_WIDTH" && !continuous;
  if (fit_width && table.width_mm > plan.printable_width_mm && table.width_mm > 0) {
    plan.scale_percent = std::max(10, plan.printable_width_mm * 100 / table.width_mm);
  }
  plan.overflow_mm = std::max(0, table.width_mm - plan.printable_width_mm);
  plan.effective_font_pt = static_cast<double>(tmpl.font_size_pt * plan.scale_percent) / 100.0;
  set_overflow_warning(tmpl, paper, plan.printable_width_mm, table.width_mm, fit_width, plan);
  return plan;
}

} // namespace xiaotu
