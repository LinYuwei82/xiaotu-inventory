#pragma once

// 打印模板域内部共享声明；仅供 core/src/print 与既有核心实现使用。

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "xiaotu/db.h"
#include "xiaotu/print_template.h"

namespace xiaotu::print_internal {

inline constexpr char kTemplateSelect[] =
    "SELECT id, code, name, target_type, target_key, page_size, orientation,"
    " paper_width_mm, paper_height_mm, margin_mm, font_size_pt, header_text, footer_text,"
    " show_page_no, is_default, status, version, is_deleted,"
    " created_at, created_by, updated_at, updated_by, paper_kind, scale_mode FROM print_template";

PrintColumnDef column_def(std::string key, std::string label, std::string type, std::string align,
                          int width_mm);

std::vector<PrintColumnDef> purchase_detail_columns();
std::vector<PrintColumnDef> purchase_supplier_columns();
std::vector<PrintColumnDef> purchase_item_columns();
std::vector<PrintColumnDef> other_flow_columns();
std::vector<PrintColumnDef> cost_adjust_columns();
std::vector<PrintColumnDef> sales_customer_columns();
std::vector<PrintColumnDef> sales_salesperson_columns();

PrintTemplate template_from_row(const Stmt& stmt);
void load_columns(Conn& conn, PrintTemplate& tmpl);

const PrintTargetDef& validate_template(PrintTemplate& tmpl);

void ensure_code_free(Conn& conn, const std::string& code, std::int64_t exclude_id);
void clear_default(Conn& conn, const std::string& target_type, const std::string& target_key,
                   std::int64_t exclude_id);
void bind_template_core(Stmt& stmt, const PrintTemplate& tmpl, int first = 1);
void bind_paper_options(Stmt& stmt, const PrintTemplate& tmpl, int first);
void insert_columns(Conn& conn, std::int64_t template_id,
                    const std::vector<PrintTemplateColumn>& columns);

bool load_active_template(Conn& conn, std::int64_t id, PrintTemplate& tmpl);
bool load_resolved_template(Conn& conn, std::string_view target_type, std::string_view target_key,
                            std::int64_t template_id, PrintTemplate& tmpl);

} // namespace xiaotu::print_internal
