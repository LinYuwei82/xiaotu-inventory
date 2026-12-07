set(XIAOTU_MAC_SOURCES
  app_lifecycle.mm
  app_menu.mm
  file_export.mm
  keychain_ipc.mm
  native_io_core.mm
  native_io_file_ops.mm
  native_io_handler.mm
  navigation_ui.mm
  print_handler.mm
  print_paper_bridge.mm
  printing.mm
  shell_window.mm
  sparkle_delegate.mm
  update_bridge.mm
  update_checks.mm
  update_http.mm
  update_install.mm
  update_platform.mm
  update_recovery_cleanup.mm
  update_startup.mm
  updater.mm
  webview.mm)
list(TRANSFORM XIAOTU_MAC_SOURCES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/mac/")

set(SHELL_SOURCES
  "${CMAKE_SOURCE_DIR}/server/src/cli_main.cpp"
  ${XIAOTU_MAC_SOURCES})

# Info.plist 里的更新地址与公钥由打包脚本通过 CMake 变量注入；空值表示更新关闭。
# 只做最小 XML 转义，避免 URL 中的 & 破坏 plist。
foreach(_update_var XIAOTU_UPDATE_MANIFEST_URL XIAOTU_UPDATE_FEED_URL XIAOTU_UPDATE_PUBKEY)
  set(${_update_var}_XML "${${_update_var}}")
  string(REPLACE "&" "&amp;" ${_update_var}_XML "${${_update_var}_XML}")
  string(REPLACE "<" "&lt;" ${_update_var}_XML "${${_update_var}_XML}")
endforeach()

# Info.plist 里的版本与构建号由根 VERSION.txt 和 PRODUCT_BUILD 注入，
# 不再在 plist 里手写，避免与二进制 / 诊断接口不一致。
set(XIAOTU_INFO_PLIST "${CMAKE_CURRENT_BINARY_DIR}/Info.plist")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/mac/Info.plist" "${XIAOTU_INFO_PLIST}" @ONLY)

add_executable(xiaotu-inventory MACOSX_BUNDLE ${SHELL_SOURCES})
target_include_directories(xiaotu-inventory PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/mac")
target_link_libraries(xiaotu-inventory PRIVATE xiaotu_server)
target_compile_definitions(xiaotu-inventory PRIVATE XIAOTU_VERSION="${PROJECT_VERSION}"
                                                     XIAOTU_WEBVIEW_SHELL=1)
if(XIAOTU_RELEASE_BUILD_EFFECTIVE)
  # 发布构建禁止「打开 dmg」的安装兜底，见 shell/mac/sparkle_support.h 的编译期检查。
  target_compile_definitions(xiaotu-inventory PRIVATE XIAOTU_RELEASE_BUILD=1)
endif()

target_link_libraries(xiaotu-inventory PRIVATE "-framework Cocoa" "-framework WebKit"
                                             "-framework Security"
                                             "-framework UniformTypeIdentifiers")
# 当前 mac 源全部为 ARC；若以后加入 MRC 文件，必须从这个列表单独排除并显式设置。
set_source_files_properties(${XIAOTU_MAC_SOURCES}
  PROPERTIES COMPILE_OPTIONS "-fobjc-arc")

# Sparkle 2 自更新：仓库内 third_party/sparkle 随包分发（与 DevCard / Mote 一致）。
# 发布/出包构建必须携带 Sparkle；缺失直接失败，避免产出「打开 dmg 让用户拖拽」的包。
# 启用时：链接 + 嵌入 Sparkle.framework 到 .app/Contents/Frameworks/
# + RPATH 指向 @loader_path/Frameworks（让 app 在运行时找到内嵌 framework）。
set(XIAOTU_SPARKLE_DIR "" CACHE PATH "Sparkle.framework 所在目录（留空使用仓库内 third_party/sparkle）")
if(NOT XIAOTU_SPARKLE_DIR AND EXISTS "${CMAKE_SOURCE_DIR}/third_party/sparkle/Sparkle.framework")
  set(XIAOTU_SPARKLE_DIR "${CMAKE_SOURCE_DIR}/third_party/sparkle")
endif()
if(XIAOTU_RELEASE_BUILD_EFFECTIVE AND NOT EXISTS "${XIAOTU_SPARKLE_DIR}/Sparkle.framework")
  message(FATAL_ERROR "发布/出包构建必须携带 Sparkle.framework：\n"
    "  期望 ${CMAKE_SOURCE_DIR}/third_party/sparkle/Sparkle.framework，\n"
    "  或用 -DXIAOTU_SPARKLE_DIR=<含 Sparkle.framework 的目录> 指定。\n"
    "  缺失时自动更新会退化为「打开 dmg 让用户拖拽」，禁止发布。")
endif()
if(XIAOTU_SPARKLE_DIR AND EXISTS "${XIAOTU_SPARKLE_DIR}/Sparkle.framework")
  target_link_libraries(xiaotu-inventory PRIVATE "-framework Sparkle")
  target_link_options(xiaotu-inventory PRIVATE
    "-F${XIAOTU_SPARKLE_DIR}"
    "-Wl,-rpath,@loader_path/../Frameworks")
  target_compile_options(xiaotu-inventory PRIVATE "-F${XIAOTU_SPARKLE_DIR}")
  target_compile_definitions(xiaotu-inventory PRIVATE XIAOTU_HAS_SPARKLE=1)
  set_target_properties(xiaotu-inventory PROPERTIES
    MACOSX_BUNDLE_FRAMEWORKS "${XIAOTU_SPARKLE_DIR}/Sparkle.framework")
  # MACOSX_BUNDLE_FRAMEWORKS 只有 Xcode 生成器会处理；Ninja/Makefiles 需要显式拷贝。
  # 用 ditto 保留 framework 的 Versions 符号链接，避免 @rpath 解析失败。
  if(NOT CMAKE_GENERATOR STREQUAL "Xcode")
    add_custom_command(TARGET xiaotu-inventory POST_BUILD
      COMMAND /usr/bin/ditto
        "${XIAOTU_SPARKLE_DIR}/Sparkle.framework"
        "$<TARGET_BUNDLE_DIR:xiaotu-inventory>/Contents/Frameworks/Sparkle.framework"
      COMMENT "嵌入 Sparkle.framework 到 .app/Contents/Frameworks")
  endif()
  message(STATUS "Sparkle: 已嵌入 ${XIAOTU_SPARKLE_DIR}/Sparkle.framework")
else()
  message(STATUS "Sparkle: 未提供，保留接入点（不自动安装）")
endif()
# 命令行可执行文件没有 bundle，用 __info_plist 段携带生成的 Info.plist（ATS 允许本地网络）。
set_target_properties(xiaotu-inventory PROPERTIES
  LINK_FLAGS "-Wl,-sectcreate,__TEXT,__info_plist,${XIAOTU_INFO_PLIST}")

# 图标：候选 A（兔耳 + 条形码）生成的 .icns 放进 .app/Contents/Resources，
# 由 Info.plist 的 CFBundleIconFile 指向；旧的 xiaotu.icns（候选 B）保留作追溯。
set(XIAOTU_ICON "${CMAKE_CURRENT_SOURCE_DIR}/mac/icon/xiaotu.icns")
set_source_files_properties("${XIAOTU_ICON}" PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
target_sources(xiaotu-inventory PRIVATE "${XIAOTU_ICON}")
set_target_properties(xiaotu-inventory PROPERTIES
  MACOSX_BUNDLE_INFO_PLIST "${XIAOTU_INFO_PLIST}"
  MACOSX_BUNDLE_ICON_FILE "xiaotu.icns"
  MACOSX_BUNDLE_BUNDLE_NAME "小兔进销存"
  MACOSX_BUNDLE_GUI_IDENTIFIER "com.simem.xiaotu"
  MACOSX_BUNDLE_BUNDLE_VERSION "${XIAOTU_BUILD}"
  MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}")
