#!/usr/bin/env bash
# Windows 发布完成摘要与复验命令；由 publish_windows.sh source。

print_windows_shell_summary() {
  [ -n "$SHELL_MANIFEST_LOCAL" ] || return 0
  # 变量名必须用 ${} 包住：macOS 自带 bash 3.2 在 UTF-8 locale 下会把紧跟其后的
  # 全角括号首字节并进变量名，set -u 时报 "SHELL_UPDATE_MODE\xef: unbound variable"。
  echo "壳清单（${SHELL_UPDATE_MODE}）：          $CDN_DOMAIN/$SHELL_MANIFEST_KEY"
  if [ "$SHELL_UPDATE_MODE" = "file" ] || [ "$SHELL_UPDATE_MODE" = "file+tree" ] || [ "$SHELL_UPDATE_MODE" = "full" ]; then
    echo "  壳 relayup 清单：          $CDN_DOMAIN/$SHELL_RELAYUP_MANIFEST_KEY"
    echo "  壳单文件：                $CDN_DOMAIN/$SHELL_ARTIFACT_KEY"
  fi
  if [ "$SHELL_UPDATE_MODE" = "full" ] || [ "$SHELL_UPDATE_MODE" = "inno" ]; then
    echo "  安装版通道（setup）：      $SETUP_PUBLIC_URL"
  fi
  if [ -n "$SHELL_TREE_MANIFEST_LOCAL" ]; then
    echo "  壳整树 relayup 清单：      $CDN_DOMAIN/$SHELL_TREE_MANIFEST_KEY"
    echo "  壳整树归档：              $CDN_DOMAIN/$SHELL_TREE_ARTIFACT_KEY"
  fi
}

print_windows_verify_commands() {
  echo ""
  echo "→ 立即验证："
  if [ "$OSS_SKIP" = "true" ]; then
    echo "  python3 tools/release/manifest_v2.py verify --manifest $MANIFEST_LOCAL --pub $SIGNING_PUB --artifact setup=$SETUP_PATH"
    if [ -n "$RELAYUP_MANIFEST_LOCAL" ]; then
      echo "  python3 tools/release/relayup_manifest.py verify --manifest $RELAYUP_MANIFEST_LOCAL --pub $SIGNING_PUB --artifact $RELAYUP_ARTIFACT_LOCAL"
    fi
  else
    echo "  curl -s $MANIFEST_PUBLIC | python3 -m json.tool | head -15"
    echo "  python3 tools/release/guard.py verify-live ${GUARD_ARGS[*]}"
  fi
}

print_windows_completion() {
  echo ""
  echo "================ 发布完成 ================"
  echo "版本 / build / channel：  $VERSION / $BUILD / $CHANNEL"
  GIT_HASH="$(git rev-parse --short HEAD 2>/dev/null || echo "unknown")"
  echo "commit：                   $GIT_HASH"
  echo "安装包下载地址：          $SETUP_PUBLIC_URL"
  echo "  sha256 / size：         $SETUP_SHA256 / $SETUP_SIZE 字节"
  [ -n "$ZIP_KEY" ] && echo "绿色包下载地址：          $ZIP_PUBLIC_URL
  sha256 / size：         $ZIP_SHA256 / $ZIP_SIZE 字节"
  echo "manifest.json：            $MANIFEST_PUBLIC"
  if [ -n "$RELAYUP_MANIFEST_LOCAL" ]; then
    echo "relayup 清单：              $CDN_DOMAIN/$RELAYUP_MANIFEST_KEY"
    echo "  产物：                    $CDN_DOMAIN/$RELAYUP_ARTIFACT_KEY"
  fi
  print_windows_shell_summary
  print_windows_verify_commands
}
