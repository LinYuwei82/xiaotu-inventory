find_package(Threads REQUIRED)

# UTF-8 边界模块：严格校验、宽窄往返、ACP 兜底、路径往返、系统错误文本。
add_executable(xiaotu_win_encoding_tests "${CMAKE_CURRENT_SOURCE_DIR}/win_encoding_tests.cpp")
target_link_libraries(xiaotu_win_encoding_tests PRIVATE win_encoding)

add_test(NAME win_encoding_smoke COMMAND xiaotu_win_encoding_tests)

add_executable(xiaotu_core_smoke
  "${CMAKE_CURRENT_SOURCE_DIR}/core_smoke.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_main_stages.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_db.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_migration_chain.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_partner_migration.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_partner_migration_later.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_partner_migration_returns.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_doc_list.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_zero_amount.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_baseline_schema.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_legacy_v12.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_cost_settlement_edges.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_users_permissions.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_items_categories_sales.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_purchase_weighted_cost.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_batch_expiry_seams.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_transfer_stocktake.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_decimal_quantities.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_supplier_archive.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_measurement_units.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_customer_finance.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_settlement_allocation.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_core_reports.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_purchase_reports.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_returns_drafts.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_document_remarks.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_fund_balances_aging.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_partner_preview.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_archive_cleanup.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_audit_log.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_cost_adjustment.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_print_templates.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_print_layout.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_sales_orders.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_purchase_orders.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_other_documents.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_concurrency.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_cost_recalc.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_reverse_negative_settings.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_credit_limits.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_document_idempotency.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_backup_restore.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_h2_order_credit.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_h3_merge_credit.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/core_d2_cycle_credit.cpp"
)
target_link_libraries(xiaotu_core_smoke PRIVATE xiaotu_core Threads::Threads)

add_test(NAME core_smoke COMMAND xiaotu_core_smoke)

add_executable(xiaotu_config_smoke "${CMAKE_CURRENT_SOURCE_DIR}/config_smoke.cpp")
target_link_libraries(xiaotu_config_smoke PRIVATE xiaotu_server Threads::Threads)

add_test(NAME config_smoke COMMAND xiaotu_config_smoke)

add_executable(xiaotu_session_smoke "${CMAKE_CURRENT_SOURCE_DIR}/session_smoke.cpp")
target_link_libraries(xiaotu_session_smoke PRIVATE xiaotu_server Threads::Threads)

add_test(NAME session_smoke COMMAND xiaotu_session_smoke)

add_executable(xiaotu_platform_paths_smoke "${CMAKE_CURRENT_SOURCE_DIR}/platform_paths_smoke.cpp")
target_link_libraries(xiaotu_platform_paths_smoke PRIVATE xiaotu_server Threads::Threads)

add_test(NAME platform_paths_smoke COMMAND xiaotu_platform_paths_smoke)

add_executable(xiaotu_xlsx_smoke "${CMAKE_CURRENT_SOURCE_DIR}/xlsx_smoke.cpp")
target_link_libraries(xiaotu_xlsx_smoke PRIVATE xiaotu_core Threads::Threads)

add_test(NAME xlsx_smoke
         COMMAND xiaotu_xlsx_smoke "${CMAKE_CURRENT_SOURCE_DIR}/data")

add_executable(xiaotu_masterdata_smoke "${CMAKE_CURRENT_SOURCE_DIR}/masterdata_smoke.cpp")
target_link_libraries(xiaotu_masterdata_smoke PRIVATE xiaotu_server Threads::Threads)

add_test(NAME masterdata_smoke COMMAND xiaotu_masterdata_smoke)

add_executable(xiaotu_opening_smoke "${CMAKE_CURRENT_SOURCE_DIR}/opening_smoke.cpp")
target_link_libraries(xiaotu_opening_smoke PRIVATE xiaotu_server Threads::Threads)

add_test(NAME opening_smoke COMMAND xiaotu_opening_smoke)

add_executable(xiaotu_report_smoke
  "${CMAKE_CURRENT_SOURCE_DIR}/report_smoke.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/report_partner_backfill.cpp")
target_link_libraries(xiaotu_report_smoke PRIVATE xiaotu_server Threads::Threads)

add_test(NAME report_smoke COMMAND xiaotu_report_smoke)

add_executable(xiaotu_api_smoke
  "${CMAKE_CURRENT_SOURCE_DIR}/api_smoke.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_test_support.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_local_mode.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_health.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_backup_health.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_login_backup.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_lockout_password.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_items_barcodes.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_invalid_export.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_export_stream.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_export_columns.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_document_list.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_quantity_validation.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_document_remarks.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_request_audit.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_edition_quota.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_settings.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_cost_basis.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_purchase_report.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_print_company.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_diagnostics.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/api_proxy_origin.cpp"
)
target_link_libraries(xiaotu_api_smoke PRIVATE xiaotu_server Threads::Threads)
# /api/diagnostics 的 relayup 快照必须与本次构建的策略一致：
# off 不应声称已链接，required/auto 找到源码时应编译进去。用同一个 CMake 变量生成期望值，
# 两套策略各自配置时都能被 api_smoke 兜住。
target_compile_definitions(xiaotu_api_smoke PRIVATE
  "XIAOTU_TEST_EXPECT_RELAYUP_POLICY=\"${XIAOTU_RELAYUP_POLICY}\""
  "XIAOTU_TEST_EXPECT_RELAYUP_COMPILED=$<BOOL:${XIAOTU_WITH_RELAYUP}>")

add_test(NAME api_smoke COMMAND xiaotu_api_smoke)

add_executable(xiaotu_system_shutdown_smoke
               "${CMAKE_CURRENT_SOURCE_DIR}/system_shutdown_smoke.cpp")
target_link_libraries(xiaotu_system_shutdown_smoke PRIVATE xiaotu_server Threads::Threads)

add_test(NAME system_shutdown_smoke COMMAND xiaotu_system_shutdown_smoke)

# 导出并发闸门：限流器与租约语义，不启动 HTTP 服务。
add_executable(xiaotu_export_gate_smoke "${CMAKE_CURRENT_SOURCE_DIR}/export_gate_smoke.cpp")
target_link_libraries(xiaotu_export_gate_smoke PRIVATE xiaotu_server Threads::Threads)

add_test(NAME export_gate_smoke COMMAND xiaotu_export_gate_smoke)

add_executable(xiaotu_report_routes_snapshot
  "${CMAKE_CURRENT_SOURCE_DIR}/report_routes_snapshot.cpp")
target_link_libraries(xiaotu_report_routes_snapshot PRIVATE xiaotu_server Threads::Threads)

add_test(NAME report_routes_snapshot COMMAND xiaotu_report_routes_snapshot)

add_executable(xiaotu_migration_v39_to_v40_smoke
  "${CMAKE_CURRENT_SOURCE_DIR}/migration_v39_to_v40_smoke.cpp")
target_link_libraries(xiaotu_migration_v39_to_v40_smoke PRIVATE xiaotu_core Threads::Threads)

add_test(NAME migration_v39_to_v40_smoke COMMAND xiaotu_migration_v39_to_v40_smoke)

add_executable(xiaotu_backup_smoke "${CMAKE_CURRENT_SOURCE_DIR}/backup_smoke.cpp")
target_link_libraries(xiaotu_backup_smoke PRIVATE xiaotu_core Threads::Threads)

add_test(NAME backup_smoke COMMAND xiaotu_backup_smoke)

# 更新意图标记、回滚恢复、丢弃库留档与业务探针。
add_executable(xiaotu_update_intent_smoke
               "${CMAKE_CURRENT_SOURCE_DIR}/update_intent_smoke.cpp")
target_link_libraries(xiaotu_update_intent_smoke PRIVATE xiaotu_server Threads::Threads)

add_test(NAME update_intent_smoke COMMAND xiaotu_update_intent_smoke)

add_executable(xiaotu_print_paper_smoke "${CMAKE_CURRENT_SOURCE_DIR}/print_paper_smoke.cpp")
target_include_directories(xiaotu_print_paper_smoke
                           PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../shell/mac")

add_test(NAME print_paper_smoke COMMAND xiaotu_print_paper_smoke)

# 壳与服务端的启动握手行（shell/common/endpoint.h）：纯 C++，mac 上即可回归。
add_executable(xiaotu_endpoint_parse_smoke
               "${CMAKE_CURRENT_SOURCE_DIR}/endpoint_parse_smoke.cpp")
target_include_directories(xiaotu_endpoint_parse_smoke
                           PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../shell/common"
                                   "${CMAKE_SOURCE_DIR}/third_party")

add_test(NAME endpoint_parse_smoke COMMAND xiaotu_endpoint_parse_smoke)

# native_io 异步 IPC 共享层：固定线程池、同文件串行、request_id 取消语义。
# 纯头文件实现，mac/Linux 上即可回归，不依赖 WebView。
add_executable(xiaotu_native_io_ipc_test
               "${CMAKE_CURRENT_SOURCE_DIR}/native_io_ipc_test.cpp")
target_include_directories(xiaotu_native_io_ipc_test
                           PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../shell/common")
target_link_libraries(xiaotu_native_io_ipc_test PRIVATE Threads::Threads)
if(WIN32)
  # timeBeginPeriod(1)：Windows 默认计时器精度约 15.6ms，会放大 5ms 睡眠，
  # 让“调用线程持续被调度”的断言失真；只影响测试进程，不改生产代码。
  target_link_libraries(xiaotu_native_io_ipc_test PRIVATE winmm)
endif()

add_test(NAME native_io_ipc COMMAND xiaotu_native_io_ipc_test)

add_executable(xiaotu_update_smoke
  "${CMAKE_CURRENT_SOURCE_DIR}/update_smoke.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/update_version_manifest.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/update_compat.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/update_v2_rollout.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/update_state_machine.cpp")
target_link_libraries(xiaotu_update_smoke PRIVATE xiaotu_core)
target_compile_definitions(xiaotu_update_smoke PRIVATE
  XIAOTU_UPDATE_VECTORS="${CMAKE_SOURCE_DIR}/tools/release/update_compare_vectors.json")

add_test(NAME update_smoke COMMAND xiaotu_update_smoke)

# 绿色版整树更新预检：可写、payload 完整性、用户文件/符号链接保护。纯头文件实现。
add_executable(xiaotu_shell_tree_precheck_test
               "${CMAKE_CURRENT_SOURCE_DIR}/shell_tree_precheck_test.cpp")
target_include_directories(xiaotu_shell_tree_precheck_test
                           PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../shell/win"
                                   "${CMAKE_CURRENT_SOURCE_DIR}/../shell/common")

add_test(NAME shell_tree_precheck COMMAND xiaotu_shell_tree_precheck_test)

# 壳自管下载纯逻辑：阶段名往返、复用判定、节流、URL 文件名推导。不依赖平台。
add_executable(xiaotu_update_download_core_smoke
               "${CMAKE_CURRENT_SOURCE_DIR}/update_download_core_smoke.cpp"
               "${CMAKE_CURRENT_SOURCE_DIR}/../shell/common/update_download_core.cpp")
target_include_directories(xiaotu_update_download_core_smoke
                           PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../shell/common")

add_test(NAME update_download_core_smoke COMMAND xiaotu_update_download_core_smoke)

# 编排层（update_engine）回归：假依赖驱动状态机全路径 + 五条内置规则 + 1.0.15 三 bug。
add_executable(xiaotu_update_engine_smoke
               "${CMAKE_CURRENT_SOURCE_DIR}/update_engine_smoke.cpp")
target_link_libraries(xiaotu_update_engine_smoke PRIVATE xiaotu_core Threads::Threads)

add_test(NAME update_engine_smoke COMMAND xiaotu_update_engine_smoke)

# 前端纯逻辑回归：金额/数量定点换算、更新状态归一与 pages.json 路由快照。
# node 只在 ctest 执行时才需要，缺它不应阻塞配置：默认不注册这两个用例并明确提示。
# CI/发布用 -DXIAOTU_REQUIRE_WEB_TESTS=ON 把它变成硬门禁，避免"以为测了实际被跳过"。
option(XIAOTU_REQUIRE_WEB_TESTS "缺少 node 时配置失败（CI/发布用）" OFF)
# 允许显式指定 node（CI/发布机），避免依赖 PATH 或上次配置留下的缓存。
set(XIAOTU_NODE "" CACHE FILEPATH "node 可执行文件路径；留空自动查找")
# find_program 会缓存结果：机器上 node 被移动/删除后，旧缓存会让 ctest 报
# "Unable to find executable ... Not Run"，看似通过数因机器而异。这里先校验缓存，
# 失效就重新查找，并补充 Windows 常见安装目录。
if(XIAOTU_NODE AND NOT EXISTS "${XIAOTU_NODE}")
  message(STATUS "XIAOTU_NODE 缓存已失效，重新查找：${XIAOTU_NODE}")
  unset(XIAOTU_NODE CACHE)
  unset(XIAOTU_NODE)
endif()
# find_program 不会覆盖已存在的缓存项：上面 set(... "" CACHE) 已把同名变量定义成
# 空串，直接 find_program(XIAOTU_NODE) 会跳过搜索，装了 node 也报"未找到"。
# 因此自动查找用独立变量名，命中后 FORCE 写回 XIAOTU_NODE。
if(NOT XIAOTU_NODE)
  find_program(XIAOTU_NODE_AUTO NAMES node node.exe
    HINTS
      "$ENV{USERPROFILE}/nodejs-lts"
      "$ENV{LOCALAPPDATA}/nodejs-lts"
      "$ENV{ProgramFiles}/nodejs")
  if(XIAOTU_NODE_AUTO)
    set(XIAOTU_NODE "${XIAOTU_NODE_AUTO}" CACHE FILEPATH
        "node 可执行文件路径；留空自动查找" FORCE)
    unset(XIAOTU_NODE_AUTO CACHE)
    unset(XIAOTU_NODE_AUTO)
  endif()
endif()

if(XIAOTU_REQUIRE_WEB_TESTS AND NOT (XIAOTU_NODE AND EXISTS "${XIAOTU_NODE}"))
  message(FATAL_ERROR
    "已启用 XIAOTU_REQUIRE_WEB_TESTS，但未找到 node。\n"
    "请安装 Node.js，或用 -DXIAOTU_NODE=/path/to/node 显式指定；本地只做编译验证可去掉该开关。")
endif()
if(XIAOTU_NODE AND EXISTS "${XIAOTU_NODE}")
  message(STATUS "前端纯逻辑测试使用 node：${XIAOTU_NODE}")
else()
  message(STATUS
    "未找到 node：update_web_normalize / web_core_format 会在 ctest 中显式标记为 SKIPPED"
    "（可用 -DXIAOTU_NODE=/path/to/node 指定）")
endif()
# 用脚本包一层：node 缺失时输出固定标记并被 CTest 记为 Skipped，而不是
# "Unable to find executable / Not Run" 这种因机器而异的失败。
add_test(NAME update_web_normalize
         COMMAND "${CMAKE_COMMAND}"
                 "-DNODE_EXECUTABLE=${XIAOTU_NODE}"
                 "-DNODE_SCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/update_web_normalize_test.mjs"
                 -P "${CMAKE_CURRENT_SOURCE_DIR}/run_node_test.cmake")
add_test(NAME web_core_format
         COMMAND "${CMAKE_COMMAND}"
                 "-DNODE_EXECUTABLE=${XIAOTU_NODE}"
                 "-DNODE_TEST_FLAG=--test"
                 "-DNODE_SCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/web_core_format_test.mjs"
                 -P "${CMAKE_CURRENT_SOURCE_DIR}/run_node_test.cmake")
set_tests_properties(update_web_normalize web_core_format PROPERTIES
                     SKIP_REGULAR_EXPRESSION "SKIP: node not found")

add_executable(xiaotu_update_service_smoke
               "${CMAKE_CURRENT_SOURCE_DIR}/update_service_smoke.cpp")
target_link_libraries(xiaotu_update_service_smoke PRIVATE xiaotu_server Threads::Threads)

add_test(NAME update_service_smoke COMMAND xiaotu_update_service_smoke)

add_executable(xiaotu_update_download_smoke
               "${CMAKE_CURRENT_SOURCE_DIR}/update_download_smoke.cpp")
target_link_libraries(xiaotu_update_download_smoke PRIVATE xiaotu_server Threads::Threads)

add_test(NAME update_download_smoke COMMAND xiaotu_update_download_smoke)

# 验签用例在进程内用 OpenSSL EVP 生成密钥与签名，不依赖命令行工具，全平台可跑。
# 该文件直接 include OpenSSL 头文件，而 core 里 OpenSSL 是 PRIVATE 链接（include 目录
# 不传递），所以这里显式再找一次并链接 OpenSSL::Crypto。
include("${CMAKE_SOURCE_DIR}/cmake/require_openssl.cmake")
xiaotu_require_openssl("tests")
add_executable(xiaotu_update_signature_test
               "${CMAKE_CURRENT_SOURCE_DIR}/update_signature_test.cpp")
target_link_libraries(xiaotu_update_signature_test
                      PRIVATE xiaotu_core Threads::Threads OpenSSL::Crypto)

add_test(NAME update_signature COMMAND xiaotu_update_signature_test)

add_executable(xiaotu_process_capture_smoke
               "${CMAKE_CURRENT_SOURCE_DIR}/process_capture_smoke.cpp")
target_link_libraries(xiaotu_process_capture_smoke PRIVATE xiaotu_server Threads::Threads)

add_test(NAME process_capture_smoke COMMAND xiaotu_process_capture_smoke)

if(UNIX)
  # 社区版不支持网络版部署（deployment.network），依赖 --server 的用例不适用。
  if(NOT XIAOTU_EDITION STREQUAL "community")
    add_test(NAME restore_lock_exit
             COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/restore_lock_exit.sh"
                     $<TARGET_FILE:xiaotu-server>)
    add_test(NAME update_api_test
             COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/update_api_test.sh"
                     $<TARGET_FILE:xiaotu-server>)
    add_test(NAME shutdown_exit
             COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/shutdown_exit.sh"
                     $<TARGET_FILE:xiaotu-server>)
    set_tests_properties(shutdown_exit PROPERTIES TIMEOUT 60)
  else()
    # 社区版必须拒绝网络版部署，而不是静默退回单机模式。
    add_test(NAME community_network_refused
             COMMAND $<TARGET_FILE:xiaotu-server> --data
                     "${CMAKE_CURRENT_BINARY_DIR}/community-network-refused" --server)
    set_tests_properties(community_network_refused PROPERTIES
      PASS_REGULAR_EXPRESSION "deployment.network"
      TIMEOUT 30)
  endif()
  add_test(NAME deploy_backup_test
           COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/deploy_backup_test.sh"
                   "${CMAKE_CURRENT_SOURCE_DIR}/../deploy/backup.sh")
  # 恢复向导走单机模式，两个版本都适用。
  add_test(NAME restore_wizard_test
           COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/restore_wizard_test.sh"
                   $<TARGET_FILE:xiaotu-server>)
  set_tests_properties(restore_wizard_test PROPERTIES TIMEOUT 120)
  add_test(NAME backup_dir_test
           COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/backup_dir_test.sh"
                   $<TARGET_FILE:xiaotu-server>)
  add_test(NAME update_manifest_test
           COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/update_manifest_test.sh")
endif()
