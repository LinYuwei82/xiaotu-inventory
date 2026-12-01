cmake_minimum_required(VERSION 3.25)

# 产品版本的唯一来源：仓库根 VERSION.txt。macOS 壳、Windows 壳与二进制
# 都从这里取值，避免 CMakeLists、Info.plist、资源文件各写一份。
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION.txt" XIAOTU_VERSION_STRING)
string(STRIP "${XIAOTU_VERSION_STRING}" XIAOTU_VERSION_STRING)
project(xiaotu_inventory VERSION ${XIAOTU_VERSION_STRING} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# MSVC 默认按系统代码页（中文 Windows 为 936）解析源码，而仓库源码是无 BOM 的 UTF-8，
# 会把中文字面量读坏并触发 C4819 / 语法错误。GCC 与 Clang 默认即 UTF-8，不需要该选项。
if(MSVC)
  add_compile_options(/utf-8)
  # 指定初始化器顺序与声明不一致是 C7560。MSVC 14.4x（本机 19.44.35230 实测）默认即
  # 按 error 处理：不带任何 /we 也编译失败（退出码 2），因此不需要 /we7560；而该开关
  # 会被 cl 判为无效参数，每个编译单元刷一条 `D9014: 值"7560"对于"/we"无效`，故移除。
  # Clang/GCC 仍走下面的 -Werror=reorder-init-list 探测。
  # Windows 分发包用静态运行库：安装后不依赖 VC++ Redistributable。
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
  # Clang/GCC 默认警告、且不同版本 flag 名不一致；探测到支持才加，release 与 dev 共用。
  include(CheckCXXCompilerFlag)
  check_cxx_compiler_flag("-Werror=reorder-init-list" XIAOTU_HAS_REORDER_INIT_LIST)
  if(XIAOTU_HAS_REORDER_INIT_LIST)
    add_compile_options(-Werror=reorder-init-list)
  endif()
endif()

if(APPLE)
  enable_language(OBJCXX)
  if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING "macOS 最低版本")
  endif()
  # 发布包要能在没装 brew 的机器上运行：OpenSSL 必须静态链接，否则 .app 会依赖
  # /opt/homebrew/.../libcrypto.3.dylib。放在顶层才能让 core 与 tests 里的
  # find_package(OpenSSL) 用同一套选择。
  set(OPENSSL_USE_STATIC_LIBS TRUE)
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "构建类型" FORCE)
endif()

# 版本：full（全功能版，默认）或 community（社区版）。
# 能力与额度取自 tools/codegen/schema/editions.json，这里只做选择，不写死数值。
set(XIAOTU_EDITION "full" CACHE STRING "版本：full（全功能版）或 community（社区版）")
message(STATUS "版本：${XIAOTU_EDITION}")

# 构建号：正式发布等于 annotated tag 的序号（v<semver>+<seq>，build = seq，见
# tools/release/release_tag.py）；出包与 CI 必须显式传入 -DXIAOTU_BUILD=<seq>。
# 本地开发留空时回落到开发占位值 999999999 并告警，配置阶段就可见。
# 未传时可回退 tools/release/gen_build.py 的内测构建号，仅用于本地验证。
set(XIAOTU_DEFAULT_BUILD "999999999")
option(XIAOTU_RELEASE_BUILD "发布/出包构建：XIAOTU_BUILD 必须显式提供（发布时传 tag 序号）" OFF)
set(XIAOTU_BUILD "" CACHE STRING "构建号（发布时传 tag 序号；开发态留空回落到 999999999）")
if(XIAOTU_RELEASE_BUILD)
  if(XIAOTU_BUILD STREQUAL "")
    message(FATAL_ERROR "发布/出包构建必须显式指定 -DXIAOTU_BUILD=<tag 序号>（build = seq，由 tools/release/release_tag.py 生成）：\n  cmake -B build -DXIAOTU_RELEASE_BUILD=ON -DXIAOTU_BUILD=<seq> ...")
  endif()
  if(NOT XIAOTU_BUILD MATCHES "^[0-9]+$")
    message(FATAL_ERROR "XIAOTU_BUILD 必须是纯数字：${XIAOTU_BUILD}")
  endif()
  if(XIAOTU_BUILD STREQUAL XIAOTU_DEFAULT_BUILD)
    message(FATAL_ERROR "发布/出包构建不能使用开发默认构建号 ${XIAOTU_DEFAULT_BUILD}")
  endif()
  # 只对本次配置生效：避免缓存把发布态带到同一目录后续的开发构建。
  # 子目录（shell）通过普通变量判断发布态——unset(CACHE) 后缓存变量在子目录不可见。
  set(XIAOTU_RELEASE_BUILD_EFFECTIVE ON)
  unset(XIAOTU_RELEASE_BUILD CACHE)
elseif(XIAOTU_BUILD STREQUAL "")
  set(XIAOTU_BUILD "${XIAOTU_DEFAULT_BUILD}" CACHE STRING "" FORCE)
endif()
if(XIAOTU_BUILD STREQUAL XIAOTU_DEFAULT_BUILD)
  message(WARNING "构建号 ${XIAOTU_BUILD} 是开发占位值，此产物不可用于发布；\n  出包请用 tools/package/package_macos.sh 并显式传 XIAOTU_BUILD（发布时用 tag 序号）。")
endif()
# 单机版更新配置：由 tools/package/package_macos.sh 在打包时注入 Info.plist。
# 三者都为空表示更新功能关闭；只提供一部分视为配置错误。
set(XIAOTU_UPDATE_MANIFEST_URL "" CACHE STRING "单机版清单地址（https）")
set(XIAOTU_UPDATE_FEED_URL "" CACHE STRING "Sparkle appcast 地址（https）")
set(XIAOTU_UPDATE_PUBKEY "HgCDvW0MQ32HFguQ/jW5fVtQh74lBsXMsyfo0sRLH1Y=" CACHE STRING "Sparkle SUPublicEDKey / updater_win 信任锚（Ed25519 公钥，base64，32 字节）")
# API 版本：破坏性协议变更时 +1，并保留 N-1 一个 MINOR 周期。
set(XIAOTU_API_VERSION "1" CACHE STRING "API 协议版本")

# 单机版壳（WKWebView + .app）默认构建；Windows / 无头开发服务器时关闭，
# 只构建 core、server 与测试，用浏览器访问 --server。
option(XIAOTU_BUILD_SHELL "构建 macOS 单机版 WebView 壳（.app）" ON)
if(XIAOTU_BUILD_SHELL AND NOT APPLE)
  message(WARNING "XIAOTU_BUILD_SHELL 仅支持 macOS，当前平台自动关闭")
  set(XIAOTU_BUILD_SHELL OFF)
endif()
message(STATUS "单机版壳：${XIAOTU_BUILD_SHELL}")

add_subdirectory(modules/win_encoding)
add_subdirectory(core)

# C++ relayup v2 是 Windows 发布包的服务端更新器，源码在独立仓库里。配置阶段必须把
# "有没有接入"变成显式状态，不能等到用户点安装更新才报 RELAYUP_UNAVAILABLE。
#   auto     — 依次查找 -DXIAOTU_RELAYUP_DIR、环境变量 XIAOTU_RELAYUP_DIR、
#              third_party/relayup、仓库同级 ../relayup；找到就接入，找不到告警关闭。
#   required — 找不到源码直接失败；发布/出包构建自动使用该策略。
#   off      — 显式不接入，配置日志明确记录。
# 运行时未编译 relayup 会返回 RELAYUP_NOT_COMPILED（见 server/src/update_routes.cpp）。
if(WIN32)
  set(_xiaotu_relayup_default "auto")
else()
  # macOS/Linux 不参与服务端 relayup 更新，避免把外部源码带进日常构建。
  set(_xiaotu_relayup_default "off")
endif()
set(XIAOTU_RELAYUP_POLICY "${_xiaotu_relayup_default}" CACHE STRING "relayup 接入策略：auto|required|off")
set_property(CACHE XIAOTU_RELAYUP_POLICY PROPERTY STRINGS auto required off)
if(NOT XIAOTU_RELAYUP_POLICY MATCHES "^(auto|required|off)$")
  message(FATAL_ERROR "XIAOTU_RELAYUP_POLICY 只能是 auto / required / off：${XIAOTU_RELAYUP_POLICY}")
endif()
# 发布态不允许"探测失败就静默降级"：除非调用方显式传 off，否则升级为 required。
if(XIAOTU_RELEASE_BUILD_EFFECTIVE AND WIN32 AND XIAOTU_RELAYUP_POLICY STREQUAL "auto")
  set(XIAOTU_RELAYUP_POLICY "required")
  message(STATUS "发布构建：relayup 策略自动升级为 required")
endif()

set(XIAOTU_RELAYUP_DIR "" CACHE PATH "relayup 源码目录（含 CMakeLists.txt）")
# 与 shell/win 的 XIAOTU_UPDATE_PUBKEY 同源；重新生成密钥时两处一起换。
set(XIAOTU_RELAYUP_PUBKEY "HgCDvW0MQ32HFguQ/jW5fVtQh74lBsXMsyfo0sRLH1Y="
    CACHE STRING "relayup 清单 Ed25519 信任锚公钥（base64，32 字节）")

set(XIAOTU_WITH_RELAYUP OFF)
if(XIAOTU_RELAYUP_POLICY STREQUAL "off")
  message(STATUS "relayup: 策略 off，不接入（本产物不支持服务端自动更新）")
else()
  set(_xiaotu_relayup_dir "")
  # 1) 显式 -DXIAOTU_RELAYUP_DIR：指向错误直接失败，不静默回退到别的目录。
  if(NOT XIAOTU_RELAYUP_DIR STREQUAL "")
    if(EXISTS "${XIAOTU_RELAYUP_DIR}/CMakeLists.txt")
      set(_xiaotu_relayup_dir "${XIAOTU_RELAYUP_DIR}")
    else()
      message(FATAL_ERROR "XIAOTU_RELAYUP_DIR 指向的目录没有 CMakeLists.txt：${XIAOTU_RELAYUP_DIR}")
    endif()
  endif()
  # 2) 环境变量 → 3) 随仓库的 third_party/relayup → 4) 构建机同级布局 ../relayup
  if(_xiaotu_relayup_dir STREQUAL "")
    foreach(_candidate "$ENV{XIAOTU_RELAYUP_DIR}"
                       "${CMAKE_CURRENT_SOURCE_DIR}/third_party/relayup"
                       "${CMAKE_CURRENT_SOURCE_DIR}/../relayup")
      if(NOT _candidate STREQUAL "" AND EXISTS "${_candidate}/CMakeLists.txt")
        set(_xiaotu_relayup_dir "${_candidate}")
        break()
      endif()
    endforeach()
  endif()

  if(_xiaotu_relayup_dir STREQUAL "")
    if(XIAOTU_RELAYUP_POLICY STREQUAL "required")
      message(FATAL_ERROR
        "relayup 策略为 required，但未找到源码（已查找 -DXIAOTU_RELAYUP_DIR、环境变量 "
        "XIAOTU_RELAYUP_DIR、third_party/relayup、../relayup）。\n"
        "  发布/出包构建必须携带更新器：请克隆 relayup 后传 "
        "-DXIAOTU_RELAYUP_DIR=<relayup 源码目录>；\n"
        "  确需出不含自动更新的产物，请显式传 -DXIAOTU_RELAYUP_POLICY=off（不可用于发布）。")
    else()
      message(WARNING
        "未找到 relayup 源码（策略 auto），本次产物不支持服务端自动更新；"
        "运行时安装更新会返回 RELAYUP_NOT_COMPILED。\n"
        "  发布请用 -DXIAOTU_RELAYUP_POLICY=required 并指定 -DXIAOTU_RELAYUP_DIR。")
    endif()
  else()
    # 打印源码版本：避免"链接到了另一份 relayup"却毫无提示。探测结果不写回 cache，
    # 防止仓库搬家后仍沿用旧的绝对路径。
    # project() 可能跨行写 VERSION（relayup 就是换行写），所以整文件读取后用
    # [^)] 跨行匹配，不能再按单行 file(STRINGS) 取。
    file(READ "${_xiaotu_relayup_dir}/CMakeLists.txt" _relayup_cmake_text)
    set(_relayup_version "")
    if(_relayup_cmake_text MATCHES
       "project\\([ \t\r\n]*relayup[^)]*VERSION[ \t\r\n]+([0-9]+\\.[0-9]+\\.[0-9]+)")
      set(_relayup_version "${CMAKE_MATCH_1}")
    endif()
    # relayup 的 project() 不带 VERSION：回退读仓库内 VERSION 文件，再回退 git describe，
    # 避免永远打印 vunknown 而看不出实际接入的版本。
    if(_relayup_version STREQUAL "" AND EXISTS "${_xiaotu_relayup_dir}/VERSION")
      file(STRINGS "${_xiaotu_relayup_dir}/VERSION" _relayup_version LIMIT_COUNT 1)
      string(STRIP "${_relayup_version}" _relayup_version)
    endif()
    if(_relayup_version STREQUAL "" AND EXISTS "${_xiaotu_relayup_dir}/.git")
      find_package(Git QUIET)
      if(GIT_EXECUTABLE)
        execute_process(
          COMMAND "${GIT_EXECUTABLE}" describe --tags --always
          WORKING_DIRECTORY "${_xiaotu_relayup_dir}"
          OUTPUT_VARIABLE _relayup_version
          RESULT_VARIABLE _relayup_git_rc
          ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
        if(NOT _relayup_git_rc EQUAL 0)
          set(_relayup_version "")
        endif()
      endif()
    endif()
    if(_relayup_version STREQUAL "")
      set(_relayup_version "unknown")
    else()
      string(REGEX REPLACE "^[vV]" "" _relayup_version "${_relayup_version}")
    endif()
    message(STATUS "relayup: ${_xiaotu_relayup_dir} (v${_relayup_version})")
    set(XIAOTU_WITH_RELAYUP ON)
    add_subdirectory("${_xiaotu_relayup_dir}" "${CMAKE_BINARY_DIR}/relayup" EXCLUDE_FROM_ALL)
  endif()
endif()

add_subdirectory(server)
if(XIAOTU_BUILD_SHELL)
  add_subdirectory(shell)
endif()

# Windows 桌面壳（WebView2）：默认关闭，且只在 Windows 上生效。
# 与上面的 XIAOTU_BUILD_SHELL（macOS .app）互不影响；非 Windows 上打开该开关只提示并忽略，
# 不会引入 WebView2 SDK 或其它新依赖，macOS/Linux 的构建内容与默认配置完全一致。
option(XIAOTU_BUILD_WIN_SHELL "在 Windows 上把 shell/win 桌面壳接入构建（需先准备 WebView2 SDK）" OFF)
if(XIAOTU_BUILD_WIN_SHELL)
  if(WIN32)
    add_subdirectory(shell/win)
  else()
    message(WARNING "XIAOTU_BUILD_WIN_SHELL 仅支持 Windows，当前平台自动关闭")
    set(XIAOTU_BUILD_WIN_SHELL OFF)
  endif()
endif()
message(STATUS "Windows 桌面壳：${XIAOTU_BUILD_WIN_SHELL}")

# 测试是独立开关：只想编服务端时用 -DBUILD_TESTING=OFF，避免测试专用依赖阻塞
# 产品构建。CI/发布显式打开，并用 -DXIAOTU_REQUIRE_WEB_TESTS=ON 保证前端测试
# 不被静默跳过。
include(CTest)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
