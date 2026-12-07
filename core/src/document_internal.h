#pragma once

// 单据模块内部共享的 DTO 与校验/流程编排声明。SQL 仓储按职责拆分到
// document/ 下的独立命名空间，调用方直接包含对应仓储头。

#include <cstdint>
#include <string>
#include <string_view>

#include "document/document_types.h"
#include "xiaotu/db.h"
#include "xiaotu/document.h"
#include "xiaotu/models.h"

namespace xiaotu::document_internal {

// --- 校验（document_validate.cpp） ---
void enforce_document_quota(Conn& conn);
CostBasis current_cost_basis(Conn& conn);
ValidatedDoc validate_document(Conn& conn, const DocInput& input,
                               const DocumentDefinition& definition, bool require_lines,
                               bool ensure_partner);
void enforce_credit_limit(Conn& conn, const DocumentDefinition& definition, const DocInput& input,
                          const ValidatedDoc& validated, std::int64_t doc_id, bool confirm_credit,
                          const std::string& mode);
void ensure_doc_version(std::int64_t doc_id, std::int64_t current, std::int64_t expected,
                        std::string_view action);
void ensure_warehouse(Conn& conn, std::int64_t warehouse_id);
std::string doc_detail(const std::string& doc_type, const ValidatedDoc& validated);

// --- 纯函数（document.cpp 定义，供过账流程调用） ---
std::int64_t header_warehouse_id(const DocumentDefinition& definition, const DocInput& input);

} // namespace xiaotu::document_internal
