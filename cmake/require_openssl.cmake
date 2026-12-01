# OpenSSL 统一查找。Ed25519 清单验签是硬依赖，不允许静默降级成 stub：
# 缺失时在配置阶段直接失败，并给出各平台可直接执行的修复命令。
#
# 用法：xiaotu_require_openssl(<用途>)，例如 core / tests / shell-win。
include_guard(GLOBAL)

function(xiaotu_require_openssl where)
  find_package(OpenSSL 3.0 QUIET)
  if(OpenSSL_FOUND)
    message(STATUS "OpenSSL (Ed25519, ${where}): ${OPENSSL_VERSION} (${OPENSSL_INCLUDE_DIR})")
    return()
  endif()

  # 版本过低时 find_package 也会返回失败，但会留下已找到的版本号，报错里要说清楚。
  set(_found "")
  if(DEFINED OPENSSL_VERSION AND NOT "${OPENSSL_VERSION}" STREQUAL "")
    set(_found "${OPENSSL_VERSION}")
  elseif(DEFINED OpenSSL_VERSION AND NOT "${OpenSSL_VERSION}" STREQUAL "")
    set(_found "${OpenSSL_VERSION}")
  endif()
  if(_found STREQUAL "")
    set(_found "未找到")
  endif()

  message(FATAL_ERROR
    "未找到可用的 OpenSSL 3.0+（${where} 需要 Ed25519 验签，不能降级为 stub）。\n"
    "  已找到的版本：${_found}\n"
    "  OPENSSL_ROOT_DIR = ${OPENSSL_ROOT_DIR}\n"
    "  CMAKE_PREFIX_PATH = ${CMAKE_PREFIX_PATH}\n"
    "  macOS  : brew install openssl@3\n"
    "           然后传 -DOPENSSL_ROOT_DIR=$(brew --prefix openssl@3)\n"
    "  Windows: choco install openssl，或传 -DOPENSSL_ROOT_DIR=\"C:/Program Files/OpenSSL-Win64\"\n"
    "  Linux  : apt install libssl-dev（或对应发行版的 openssl-devel）")
endfunction()
