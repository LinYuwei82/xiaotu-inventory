# 小兔进销存 Windows 桌面壳
#
# 两种用法：
#   1) 独立工程（默认）：
#        .\shell\win\fetch-webview2.ps1
#        $env:XIAOTU_BUILD = "<gen_build.py 生成>"
#        cmake -S shell\win -B shell\win\build -G Ninja -DCMAKE_BUILD_TYPE=Release -DXIAOTU_RELEASE_BUILD=ON
#        cmake --build shell\win\build
#      发布构建必须带 -DXIAOTU_RELEASE_BUILD=ON（或环境变量 XIAOTU_BUILD），
#      缺构建号或使用开发占位值时 configure 阶段直接失败。
#      WebView2 SDK 默认取 shell\win\.cache\webview2（fetch-webview2.ps1 产出）；
#      也可用 -DXIAOTU_WEBVIEW2_DIR=<nuget 包解压根目录> 直接指向解压目录，
#      头文件同时支持 <DIR>/include 与 <DIR>/build/native/include 两种布局。
#   2) 接入顶层构建（仅 Windows，默认关闭）：
#        cmake --preset windows-release -DXIAOTU_BUILD_WIN_SHELL=ON
#
# 产物：xiaotu-shell.exe（需与 xiaotu-server.exe 同目录运行）
cmake_minimum_required(VERSION 3.25)

# 产品版本沿用仓库根 VERSION.txt，避免 Windows 壳另写一份。
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/../../VERSION.txt" XIAOTU_VERSION_STRING)
string(STRIP "${XIAOTU_VERSION_STRING}" XIAOTU_VERSION_STRING)

# 作为顶层工程的子目录时不重复 project()，沿用父工程的编译器、标准与运行库设置。
if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(xiaotu_shell_win VERSION ${XIAOTU_VERSION_STRING} LANGUAGES CXX)
endif()

if (NOT WIN32)
  message(FATAL_ERROR "shell/win 只能在 Windows 上构建")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 与顶层工程一致：静态运行库（Release /MT、Debug /MTd），不依赖 VC++ Redistributable。
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(XIAOTU_WEBVIEW2_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.cache/webview2" CACHE PATH
    "WebView2 SDK 目录：fetch-webview2.ps1 产出的扁平布局，或 nuget 包解压后的根目录")

# 架构子目录：x64 / arm64。MSVC 没有 CMAKE_SYSTEM_PROCESSOR 语义，优先看生成器平台。
if (CMAKE_GENERATOR_PLATFORM MATCHES "ARM64" OR CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$")
  set(_wv2_arch "arm64")
else()
  set(_wv2_arch "x64")
endif()

# 头文件目录支持两种布局：
#   1) fetch-webview2.ps1 / 手工整理：<DIR>/include/WebView2.h
#   2) nuget 包直接解压：            <DIR>/build/native/include/WebView2.h
set(_wv2_include_dir "")
foreach(_candidate
    "${XIAOTU_WEBVIEW2_DIR}/include"
    "${XIAOTU_WEBVIEW2_DIR}/build/native/include")
  if (EXISTS "${_candidate}/WebView2.h")
    set(_wv2_include_dir "${_candidate}")
    break()
  endif()
endforeach()

set(_wv2_header "${_wv2_include_dir}/WebView2.h")
set(_wv2_lib_dir "${XIAOTU_WEBVIEW2_DIR}/build/native/${_wv2_arch}")
set(_wv2_lib "${_wv2_lib_dir}/WebView2LoaderStatic.lib")

# SDK 版本：fetch 脚本写 .version；直接解压 nuget 包时从 nuspec 读；都没有就显示未知。
set(_wv2_version "")
if (EXISTS "${XIAOTU_WEBVIEW2_DIR}/.version")
  file(READ "${XIAOTU_WEBVIEW2_DIR}/.version" _wv2_version)
  string(STRIP "${_wv2_version}" _wv2_version)
elseif (EXISTS "${XIAOTU_WEBVIEW2_DIR}/Microsoft.Web.WebView2.nuspec")
  file(READ "${XIAOTU_WEBVIEW2_DIR}/Microsoft.Web.WebView2.nuspec" _wv2_nuspec)
  string(REGEX MATCH "<version>([^<]+)</version>" _wv2_match "${_wv2_nuspec}")
  if (_wv2_match)
    set(_wv2_version "${CMAKE_MATCH_1}")
  endif()
endif()

if (NOT EXISTS "${_wv2_header}" OR NOT EXISTS "${_wv2_lib}")
  message(FATAL_ERROR
    "未找到 WebView2 SDK（目标架构：${_wv2_arch}）。\n"
    "  XIAOTU_WEBVIEW2_DIR = ${XIAOTU_WEBVIEW2_DIR}\n"
    "  已查找头文件：\n"
    "    ${XIAOTU_WEBVIEW2_DIR}/include/WebView2.h\n"
    "    ${XIAOTU_WEBVIEW2_DIR}/build/native/include/WebView2.h\n"
    "  已查找库文件：\n"
    "    ${_wv2_lib}\n"
    "请先运行：\n"
    "  powershell -ExecutionPolicy Bypass -File \"${CMAKE_CURRENT_SOURCE_DIR}/fetch-webview2.ps1\"\n"
    "也可以把 -DXIAOTU_WEBVIEW2_DIR 指向 nuget 包解压后的根目录。")
endif()

if (_wv2_version STREQUAL "")
  message(STATUS "WebView2 SDK：版本未知（${_wv2_arch}）")
else()
  message(STATUS "WebView2 SDK：${_wv2_version}（${_wv2_arch}）")
endif()

# ---- core 更新模块（独立工程直接 add 源文件，顶层构建时用 xiaotu_core target） ----
set(_repo_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(_core_include "${_repo_root}/core/include")
set(_third_party "${_repo_root}/third_party")

# 独立构建（cmake -S shell/win）时没有父工程的 win_encoding 目标，这里补一个；
# 接入顶层构建时直接复用已有的同名目标。
if (NOT TARGET win_encoding)
  add_library(win_encoding STATIC
    "${_repo_root}/modules/win_encoding/src/encoding.cpp")
  target_include_directories(win_encoding PUBLIC
    "${_repo_root}/modules/win_encoding/include")
  target_compile_features(win_encoding PUBLIC cxx_std_20)
  if (MSVC)
    target_compile_options(win_encoding PRIVATE /utf-8 /W4)
    target_compile_definitions(win_encoding PRIVATE UNICODE _UNICODE)
  endif()
endif()

if (TARGET xiaotu_core)
  set(_core_link xiaotu_core)
else()
  add_library(xiaotu_core_updater STATIC
    "${_repo_root}/core/src/update_legacy/update_version.cpp"
    "${_repo_root}/core/src/update_legacy/update_json.cpp"
    "${_repo_root}/core/src/update_legacy/update_manifest.cpp"
    "${_repo_root}/core/src/update_legacy/update_manifest_v2.cpp"
    "${_repo_root}/core/src/update_legacy/update_rollout.cpp"
    "${_repo_root}/core/src/update_legacy/update_decision.cpp"
    "${_repo_root}/core/src/update_engine.cpp"
    "${_repo_root}/core/src/update_signature.cpp"
    "${_repo_root}/core/src/update_state.cpp"
    "${_repo_root}/core/src/log.cpp")
  target_include_directories(xiaotu_core_updater PUBLIC
    "${_core_include}"
    "${_third_party}"
    "${_repo_root}/cmake")
  # 独立构建没有父工程的 -DXIAOTU_BUILD，改从同名 CMake 变量 / 环境变量读，
  # 与仓库根 CMakeLists 同一套语义：XIAOTU_RELEASE_BUILD=ON 时缺构建号、非数字或
  # 仍为开发占位值都直接 FATAL；本地开发回落到 999999999 并告警。
  # 发布包必须与服务端、清单使用同一个 build 号：core 的更新判定是
  # `manifest.build <= 当前 build → 无更新`，若壳的 build 落后于清单，
  # 客户端会每次都提示有新版本、装完仍然提示。
  option(XIAOTU_RELEASE_BUILD "发布/出包构建：XIAOTU_BUILD 必须显式提供（取发布 tag 序号）" OFF)
  set(XIAOTU_DEFAULT_BUILD "999999999")
  # 来源优先级：-DXIAOTU_BUILD → 环境变量 XIAOTU_BUILD（tools\package\package_windows.ps1 用这个）
  set(_build_epoch "${XIAOTU_BUILD}")
  if (_build_epoch STREQUAL "" AND NOT "$ENV{XIAOTU_BUILD}" STREQUAL "")
    set(_build_epoch "$ENV{XIAOTU_BUILD}")
  endif()
  if (_build_epoch STREQUAL "")
    if (XIAOTU_RELEASE_BUILD)
      message(FATAL_ERROR "发布/出包构建必须显式指定 -DXIAOTU_BUILD=<build> 或环境变量 XIAOTU_BUILD，推荐：\n  BUILD=$(python3 tools/release/gen_build.py --product xiaotu --repo-root .)\n  cmake -S shell/win -B shell/win/build -DXIAOTU_RELEASE_BUILD=ON -DXIAOTU_BUILD=$BUILD ...")
    endif()
    set(_build_epoch "${XIAOTU_DEFAULT_BUILD}")
    message(WARNING
      "未设置 XIAOTU_BUILD，壳的构建号回退为开发占位值 ${_build_epoch}（仅适合本地开发）。"
      "发布包请用 -DXIAOTU_RELEASE_BUILD=ON 并显式传入构建号。")
  endif()
  if (NOT _build_epoch MATCHES "^[0-9]+$")
    message(FATAL_ERROR "XIAOTU_BUILD 必须是纯数字：${_build_epoch}")
  endif()
  if (XIAOTU_RELEASE_BUILD AND _build_epoch STREQUAL XIAOTU_DEFAULT_BUILD)
    message(FATAL_ERROR "发布构建（XIAOTU_RELEASE_BUILD=ON）不能使用开发默认构建号 ${XIAOTU_DEFAULT_BUILD}，请用 gen_build.py 生成")
  endif()
  # 只对本次配置生效：避免缓存把发布态带到同一目录后续的开发构建。
  # 用普通变量记录发布态（unset CACHE 后 cache 变量在文件后半段不再可见）。
  if (XIAOTU_RELEASE_BUILD)
    set(XIAOTU_RELEASE_BUILD_EFFECTIVE ON)
  endif()
  unset(XIAOTU_RELEASE_BUILD CACHE)
  # 让下面的壳目标 compile_definitions 也能拿到
  set(XIAOTU_BUILD "${_build_epoch}")
  target_compile_definitions(xiaotu_core_updater PUBLIC
    XIAOTU_VERSION="${XIAOTU_VERSION_STRING}"
    XIAOTU_BUILD=${_build_epoch}
    XIAOTU_BUILD_STR="${_build_epoch}"
    XIAOTU_API_VERSION=1
    XIAOTU_EDITION_CODE="full")
  target_compile_options(xiaotu_core_updater PUBLIC /utf-8)
  set(_core_link xiaotu_core_updater)
endif()

# OpenSSL 3.0（Ed25519 验签），独立工程和顶层都要。
# 查找与失败提示统一在 cmake/require_openssl.cmake。
include("${_repo_root}/cmake/require_openssl.cmake")
xiaotu_require_openssl("shell/win")
if (NOT TARGET xiaotu_core)
  target_link_libraries(xiaotu_core_updater PRIVATE win_encoding OpenSSL::SSL OpenSSL::Crypto bcrypt)
  target_compile_definitions(xiaotu_core_updater PUBLIC XIAOTU_HAS_OPENSSL=1)
endif()

# trust anchor 公钥（Ed25519，base64，32 字节），与 macOS Info.plist SUPublicEDKey 同源。
# 默认值来自 build 机 .config/xiaotu-updates/update_signing_2026.pub.pem 取 DER 最后 32 字节 base64。
# 构建时可用 -DXIAOTU_UPDATE_PUBKEY=<base64> 覆盖，换密钥时只需改这一处。
set(XIAOTU_UPDATE_PUBKEY "HgCDvW0MQ32HFguQ/jW5fVtQh74lBsXMsyfo0sRLH1Y=" CACHE STRING "更新清单 Ed25519 信任锚公钥（base64）")
if (XIAOTU_UPDATE_PUBKEY)
  message(STATUS "更新公钥：已配置")
else()
  message(STATUS "更新公钥：未配置（将跳过 C++ 侧验签）")
endif()

# ---- relayup（壳单文件自更新，P0）----
# 壳的更新器和 server 共用一份 C++ relayup 源码，但产品名 / feed / work_root 独立。
# 顶层构建时沿用根 CMakeLists 的 XIAOTU_RELAYUP_POLICY；独立构建（cmake -S shell/win）
# 用同一套语义：auto 找不到就告警关闭，required 直接失败，off 明确不接入。
if(NOT DEFINED XIAOTU_RELAYUP_POLICY)
  set(XIAOTU_RELAYUP_POLICY "auto")
endif()
if(NOT XIAOTU_RELAYUP_POLICY MATCHES "^(auto|required|off)$")
  message(FATAL_ERROR "XIAOTU_RELAYUP_POLICY 只能是 auto / required / off：${XIAOTU_RELAYUP_POLICY}")
endif()
# 独立构建的发布态同样不允许静默降级（顶层构建根 CMakeLists 已处理）。
if(XIAOTU_RELEASE_BUILD_EFFECTIVE AND XIAOTU_RELAYUP_POLICY STREQUAL "auto")
  set(XIAOTU_RELAYUP_POLICY "required")
endif()

set(XIAOTU_RELAYUP_PUBKEY "HgCDvW0MQ32HFguQ/jW5fVtQh74lBsXMsyfo0sRLH1Y="
    CACHE STRING "relayup 壳清单 Ed25519 信任锚公钥（base64，32 字节）")
set(XIAOTU_SHELL_WITH_RELAYUP OFF)
if(XIAOTU_RELAYUP_POLICY STREQUAL "off")
  message(STATUS "壳 relayup: 策略 off，壳回落 Inno / 绿色包通道")
elseif(TARGET relayup_core)
  # 顶层构建已接入，直接复用。
  set(XIAOTU_SHELL_WITH_RELAYUP ON)
else()
  if(NOT DEFINED XIAOTU_RELAYUP_DIR)
    set(XIAOTU_RELAYUP_DIR "" CACHE PATH "relayup 源码目录（含 CMakeLists.txt）")
  endif()
  set(_shell_relayup_dir "")
  if(NOT XIAOTU_RELAYUP_DIR STREQUAL "")
    if(EXISTS "${XIAOTU_RELAYUP_DIR}/CMakeLists.txt")
      set(_shell_relayup_dir "${XIAOTU_RELAYUP_DIR}")
    else()
      message(FATAL_ERROR "XIAOTU_RELAYUP_DIR 指向的目录没有 CMakeLists.txt：${XIAOTU_RELAYUP_DIR}")
    endif()
  endif()
  if(_shell_relayup_dir STREQUAL "")
    foreach(_candidate "$ENV{XIAOTU_RELAYUP_DIR}"
                       "${_repo_root}/third_party/relayup"
                       "${_repo_root}/../relayup")
      if(NOT _candidate STREQUAL "" AND EXISTS "${_candidate}/CMakeLists.txt")
        set(_shell_relayup_dir "${_candidate}")
        break()
      endif()
    endforeach()
  endif()
  if(_shell_relayup_dir STREQUAL "")
    if(XIAOTU_RELAYUP_POLICY STREQUAL "required")
      message(FATAL_ERROR
        "relayup 策略为 required，但未找到源码（已查找 -DXIAOTU_RELAYUP_DIR、环境变量 "
        "XIAOTU_RELAYUP_DIR、third_party/relayup、../relayup）。\n"
        "  请用 -DXIAOTU_RELAYUP_DIR=<relayup 源码目录> 指定。")
    else()
      message(WARNING
        "未找到 relayup 源码（策略 auto），壳单文件自更新关闭，回落 Inno / 绿色包通道。\n"
        "  发布请用 -DXIAOTU_RELAYUP_POLICY=required 并指定 -DXIAOTU_RELAYUP_DIR。")
    endif()
  else()
    message(STATUS "壳 relayup: ${_shell_relayup_dir}")
    set(XIAOTU_SHELL_WITH_RELAYUP ON)
    add_subdirectory("${_shell_relayup_dir}" "${CMAKE_BINARY_DIR}/relayup" EXCLUDE_FROM_ALL)
  endif()
endif()

# 桥接库单独编译：relayup 公开头使用 C++23 std::expected，不能混进壳的 C++20 翻译单元。
add_library(xiaotu_shell_relayup STATIC shell_relayup.cpp)
target_include_directories(xiaotu_shell_relayup PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
if(MSVC)
  # 源码含中文字面量；与壳主体一致按 UTF-8 解析。
  target_compile_options(xiaotu_shell_relayup PRIVATE /utf-8 /W4 /EHsc)
endif()
if(XIAOTU_SHELL_WITH_RELAYUP AND TARGET relayup_core)
  set_target_properties(xiaotu_shell_relayup PROPERTIES
    CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
  target_compile_definitions(xiaotu_shell_relayup PUBLIC XIAOTU_SHELL_WITH_RELAYUP=1)
  if(XIAOTU_RELAYUP_PUBKEY)
    target_compile_definitions(xiaotu_shell_relayup PRIVATE
      "XIAOTU_SHELL_RELAYUP_PUBKEY_BASE64=\"${XIAOTU_RELAYUP_PUBKEY}\"")
  endif()
  target_link_libraries(xiaotu_shell_relayup PUBLIC relayup_core)
endif()

add_executable(xiaotu-shell WIN32
  main.cpp
  shell_common.cpp
  shell_dispatch.cpp
  updater_host.cpp
  native_io_host.cpp
  native_io_ipc_win.cpp
  native_io_operations.cpp
  native_file_io.cpp
  print_pdf.cpp
  webview_events.cpp
  server_process.cpp
  window_messages.cpp
  updater_win.cpp
  updater_store.cpp
  updater_install.cpp
  update_install_result.cpp
  updater_support.cpp
  update_downloader.cpp
  win_http.cpp
  download_prune.cpp
  "${CMAKE_CURRENT_SOURCE_DIR}/../common/update_download_core.cpp"
  update_guard.cpp
  shell_paths.cpp
  shell_log.cpp
  window_state.cpp
  app.manifest)

# 版本与图标资源：产品版本来自根 VERSION，图标与 macOS 同为候选 A。
set(XIAOTU_WIN_ICON "${CMAKE_CURRENT_SOURCE_DIR}/../../packaging/win/xiaotu.ico")
if (NOT EXISTS "${XIAOTU_WIN_ICON}")
  message(FATAL_ERROR "未找到 Windows 图标：${XIAOTU_WIN_ICON}")
endif()
# 传给 rc.exe 的路径保持正斜杠：反斜杠会被 RC 当作转义，路径在 \x 处被截断，
# 报 RC2135 file not found: D:\projects。
file(TO_CMAKE_PATH "${XIAOTU_WIN_ICON}" XIAOTU_WIN_ICON_RC)
configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/version.rc.in"
  "${CMAKE_CURRENT_BINARY_DIR}/version.rc"
  @ONLY)
target_sources(xiaotu-shell PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/version.rc")
# version.rc 只引用 ico 路径，内容不随图标变化；显式声明依赖，
# 换图标后 reconfigure + build 才会重新编译资源，不必手动 clean。
set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/version.rc"
  PROPERTIES OBJECT_DEPENDS "${XIAOTU_WIN_ICON}")

target_include_directories(xiaotu-shell PRIVATE
  "${_wv2_include_dir}"
  "${_core_include}"
  "${_third_party}"
  "${CMAKE_CURRENT_SOURCE_DIR}"
  # 宿主壳共享契约（host_contract.h / endpoint.h）。
  "${CMAKE_CURRENT_SOURCE_DIR}/../common")
target_link_directories(xiaotu-shell PRIVATE "${_wv2_lib_dir}")

# 源码含中文字面量，MSVC 默认按系统代码页解析会出错。
target_compile_options(xiaotu-shell PRIVATE /utf-8 /W4 /EHsc)
target_compile_definitions(xiaotu-shell PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
                                       XIAOTU_UPDATE_PUBKEY="${XIAOTU_UPDATE_PUBKEY}"
                                       XIAOTU_BUILD_STR="${XIAOTU_BUILD}")

target_link_libraries(xiaotu-shell PRIVATE
  WebView2LoaderStatic
  ${_core_link}
  xiaotu_shell_relayup
  win_encoding
  OpenSSL::SSL OpenSSL::Crypto
  winhttp bcrypt
  ole32 oleaut32 user32 shell32 gdi32)

# 壳单文件更新需要随包分发 relayup_app.exe；独立构建时一并产出。
if(TARGET relayup_app)
  add_dependencies(xiaotu-shell relayup_app)
endif()

# 头文件拷到产物目录旁，方便与 xiaotu-server.exe 一起分发。
add_custom_command(TARGET xiaotu-shell POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${CMAKE_CURRENT_SOURCE_DIR}/README.md"
          "$<TARGET_FILE_DIR:xiaotu-shell>/shell-README.md"
  VERBATIM)

# OpenSSL 运行时 DLL（libcrypto-3-x64.dll / libssl-3-x64.dll）：Windows 上
# find_package 给的是导入库，壳运行时要动态加载这些 DLL。构建机的 OpenSSL
# 目录布局统一是 <root>/include + <root>/bin（choco / vcpkg / 自编译都一样），
# 把 bin 下的运行时 DLL 拷到壳旁边，避免单独拷走 exe 或出包后启动就报
# 「由于找不到 libcrypto-3-x64.dll，无法继续执行代码」。
get_filename_component(_openssl_root "${OPENSSL_INCLUDE_DIR}" DIRECTORY)
file(GLOB _openssl_runtime_dlls
  "${_openssl_root}/bin/libcrypto-*.dll"
  "${_openssl_root}/bin/libssl-*.dll")
if (_openssl_runtime_dlls)
  add_custom_command(TARGET xiaotu-shell POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_openssl_runtime_dlls}
            "$<TARGET_FILE_DIR:xiaotu-shell>"
    VERBATIM)
else()
  message(WARNING
    "未找到 OpenSSL 运行时 DLL（${_openssl_root}/bin/libcrypto-*.dll）。"
    "壳单独运行或出包后在未装 OpenSSL 的机器上会启动失败。")
endif()
