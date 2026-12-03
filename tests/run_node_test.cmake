# 运行一个前端纯逻辑测试；node 缺失时输出固定标记，由 CTest 记为 SKIPPED。
# 参数：
#   NODE_EXECUTABLE  node 路径（可能为空）
#   NODE_SCRIPT      要执行的 .mjs
#   NODE_TEST_FLAG   可选，如 --test
if(NOT DEFINED NODE_EXECUTABLE OR NOT EXISTS "${NODE_EXECUTABLE}")
  # 固定前缀供上层 SKIP_REGULAR_EXPRESSION 匹配，不要改。
  message(FATAL_ERROR "SKIP: node not found (NODE_EXECUTABLE='${NODE_EXECUTABLE}')")
endif()

set(_args)
if(DEFINED NODE_TEST_FLAG AND NOT "${NODE_TEST_FLAG}" STREQUAL "")
  list(APPEND _args "${NODE_TEST_FLAG}")
endif()
list(APPEND _args "${NODE_SCRIPT}")

execute_process(COMMAND "${NODE_EXECUTABLE}" ${_args} RESULT_VARIABLE _rc)
if(NOT _rc EQUAL 0)
  message(FATAL_ERROR "node test failed (${_rc}): ${NODE_EXECUTABLE} ${_args}")
endif()
