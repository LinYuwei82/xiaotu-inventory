#!/usr/bin/env bash
# OSS 上传、CDN 刷新与线上门禁；由 publish_windows.sh source。

oss_upload() {
  # oss_upload <local_path> <oss_key> <cache_control> <content_type>
  local LP="$1" OK="$2" CC="$3" CT="$4"
  "$OSS_PY" - "$OSS_BUCKET" "$OSS_REGION" "$OSS_ACCESS_KEY_ID" "$OSS_ACCESS_KEY_SECRET" \
    "$LP" "$OK" "$CC" "$CT" <<'PY_EOF'
import sys, oss2
bucket, region, ak, sk, lp, ok, cc, ct = sys.argv[1:]
endpoint = f"https://oss-{region}.aliyuncs.com"
bkt = oss2.Bucket(oss2.Auth(ak, sk), endpoint, bucket)
with open(lp, "rb") as f:
    bkt.put_object(ok, f, headers={"Cache-Control": cc, "Content-Type": ct})
print(f"  ✓ {ok}  ({ct}, {cc})")
PY_EOF
}

upload_shell_manifests() {
  [ -n "$SHELL_MANIFEST_LOCAL" ] || return 0
  if [ "$SHELL_UPDATE_MODE" = "file" ] || [ "$SHELL_UPDATE_MODE" = "file+tree" ] || [ "$SHELL_UPDATE_MODE" = "full" ]; then
    echo "===== ④d 上传壳单文件 → $SHELL_ARTIFACT_KEY"
    oss_upload "$SHELL_ARTIFACT_LOCAL" "$SHELL_ARTIFACT_KEY" \
      "public, max-age=31536000, immutable" "application/octet-stream"
    echo "===== ④d 上传壳 relayup 清单 → $SHELL_RELAYUP_MANIFEST_KEY"
    oss_upload "$SHELL_RELAYUP_MANIFEST_LOCAL" "$SHELL_RELAYUP_MANIFEST_KEY" \
      "no-cache, max-age=60" "application/json"
    if [ -n "$SHELL_TREE_MANIFEST_LOCAL" ]; then
      echo "===== ④d 上传壳整树归档 → $SHELL_TREE_ARTIFACT_KEY"
      oss_upload "$SHELL_TREE_ARTIFACT_LOCAL" "$SHELL_TREE_ARTIFACT_KEY" \
        "public, max-age=31536000, immutable" "application/zip"
      echo "===== ④d 上传壳整树 relayup 清单 → $SHELL_TREE_MANIFEST_KEY"
      oss_upload "$SHELL_TREE_MANIFEST_LOCAL" "$SHELL_TREE_MANIFEST_KEY" \
        "no-cache, max-age=60" "application/json"
    fi
  fi
  echo "===== ④d 上传壳清单 → $SHELL_MANIFEST_KEY"
  oss_upload "$SHELL_MANIFEST_LOCAL" "$SHELL_MANIFEST_KEY" \
    "no-cache, max-age=60" "application/json"
}

upload_windows_release() {
  if [ "$OSS_SKIP" = "true" ]; then
    print_windows_dry_run
    return 0
  fi
  echo ""
  echo "===== ④ 上传安装包 → $SETUP_KEY"
  oss_upload "$SETUP_PATH" "$SETUP_KEY" \
    "public, max-age=31536000, immutable" "application/octet-stream"
  if [ -n "$ZIP_KEY" ]; then
    echo "===== ④ 上传绿色包 → $ZIP_KEY"
    oss_upload "$ZIP_PATH" "$ZIP_KEY" \
      "public, max-age=31536000, immutable" "application/zip"
  fi
  if [ -n "$RELEASE_NOTES_FILE" ]; then
    echo "===== ④ 上传发行说明 → $NOTES_KEY"
    oss_upload "$RELEASE_NOTES_FILE" "$NOTES_KEY" \
      "public, max-age=3600" "text/html; charset=utf-8"
  fi
  echo "===== ④ 上传 manifest.json → $MANIFEST_KEY"
  oss_upload "$MANIFEST_LOCAL" "$MANIFEST_KEY" \
    "no-cache, max-age=60" "application/json"
  upload_shell_manifests
  if [ -n "$RELAYUP_MANIFEST_LOCAL" ]; then
    echo "===== ④c 上传 relayup 清单 → $RELAYUP_MANIFEST_KEY"
    oss_upload "$RELAYUP_ARTIFACT_LOCAL" "$RELAYUP_ARTIFACT_KEY" \
      "public, max-age=31536000, immutable" "application/octet-stream"
    oss_upload "$RELAYUP_MANIFEST_LOCAL" "$RELAYUP_MANIFEST_KEY" \
      "no-cache, max-age=60" "application/json"
  fi
  echo ""
  echo "===== ④b 线上门禁"
  python3 "$GUARD_PY" verify-live "${GUARD_ARGS[@]}"
}

print_windows_dry_run() {
  echo ""
  echo "===== ④ [dry-run] 将上传 $SETUP_KEY + $MANIFEST_KEY"
  [ -n "$ZIP_KEY" ] && echo "===== ④ [dry-run] 将上传 $ZIP_KEY"
  [ -n "$RELEASE_NOTES_FILE" ] && echo "===== ④ [dry-run] 将上传 $NOTES_KEY"
  if [ -n "$RELAYUP_MANIFEST_LOCAL" ]; then
    echo "===== ④ [dry-run] 将上传 $RELAYUP_ARTIFACT_KEY + $RELAYUP_MANIFEST_KEY"
  fi
  if [ -n "$SHELL_MANIFEST_LOCAL" ]; then
    if [ "$SHELL_UPDATE_MODE" = "file" ] || [ "$SHELL_UPDATE_MODE" = "file+tree" ] || [ "$SHELL_UPDATE_MODE" = "full" ]; then
      echo "===== ④ [dry-run] 将上传 $SHELL_ARTIFACT_KEY + $SHELL_RELAYUP_MANIFEST_KEY"
    fi
    if [ -n "$SHELL_TREE_MANIFEST_LOCAL" ]; then
      echo "===== ④ [dry-run] 将上传 $SHELL_TREE_ARTIFACT_KEY + $SHELL_TREE_MANIFEST_KEY"
    fi
    echo "===== ④ [dry-run] 将上传 $SHELL_MANIFEST_KEY"
  fi
}

purge_windows_cdn() {
  if [ "$OSS_SKIP" != "true" ] && [ "$PURGE" = "true" ]; then
    echo ""
    echo "===== ⑤ purge CDN 缓存"
    purge_urls=("$SETUP_PUBLIC_URL" "$MANIFEST_PUBLIC")
    [ -n "$ZIP_KEY" ] && purge_urls+=("$ZIP_PUBLIC_URL")
    [ -n "$RELEASE_NOTES_FILE" ] && purge_urls+=("$RELEASE_NOTES_URL")
    for url in "${purge_urls[@]}"; do
      if command -v aliyun >/dev/null 2>&1; then
        if aliyun cdn RefreshObjectCaches --ObjectPath "$url" >/dev/null 2>&1; then
          echo "  ✓ $url"
        else
          echo "  ✗ purge 失败：${url}（手动 purge）"
        fi
      else
        echo "  (手动 purge：$url)"
      fi
    done
  elif [ "$OSS_SKIP" != "true" ]; then
    echo ""
    echo "===== ⑤ 跳过 purge（PURGE=false）"
  fi
}
