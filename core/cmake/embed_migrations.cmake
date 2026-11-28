# 把 core/migrations/vNNN_*.sql 生成内嵌头（构建期调用，勿手改生成结果）。
#
# 入参：
#   MIGRATION_DIR  迁移脚本目录
#   OUTPUT         生成的头文件路径
#
# 文件名约定：v001_initial_schema.sql → version=1，name=v1_initial_schema。
# SQL 原文按字节写入 raw string，checksum 必须与文件化之前完全一致。

file(GLOB migration_files "${MIGRATION_DIR}/v[0-9][0-9][0-9]_*.sql")
list(SORT migration_files)
if(NOT migration_files)
  message(FATAL_ERROR "未找到迁移脚本：${MIGRATION_DIR}/vNNN_*.sql")
endif()

set(content "// 构建期生成：改 core/migrations/vNNN_*.sql，不要手改本文件。\n")
string(APPEND content "#pragma once\n\n")
string(APPEND content "namespace xiaotu {\n\n")
string(APPEND content "struct EmbeddedMigration {\n")
string(APPEND content "  int version;\n")
string(APPEND content "  const char* name;\n")
string(APPEND content "  const char* sql;\n")
string(APPEND content "};\n\n")
string(APPEND content "inline constexpr EmbeddedMigration kEmbeddedMigrations[] = {\n")

foreach(file IN LISTS migration_files)
  get_filename_component(stem "${file}" NAME_WE)  # v001_initial_schema
  if(NOT stem MATCHES "^v0*([0-9]+)_(.*)$")
    message(FATAL_ERROR "迁移文件名不合规（应为 vNNN_name.sql）：${stem}")
  endif()
  set(version "${CMAKE_MATCH_1}")
  set(suffix "${CMAKE_MATCH_2}")
  file(READ "${file}" sql)
  string(APPEND content "    {${version}, \"v${version}_${suffix}\", R\"SQL(${sql})SQL\"},\n")
endforeach()

string(APPEND content "};\n\n}  // namespace xiaotu\n")
file(WRITE "${OUTPUT}" "${content}")
