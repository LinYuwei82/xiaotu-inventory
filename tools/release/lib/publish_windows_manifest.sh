#!/usr/bin/env bash
# Windows v2 主清单生成、本地验签与发布门禁；由 publish_windows.sh source。

build_windows_manifest() {
  # ---- ① 生成并签名 manifest.json（v2）----
  MANIFEST_ARGS=(
    generate
    --product "$PRODUCT"
    --channel "$CHANNEL"
    --platform windows
    --version "$VERSION"
    --build "$BUILD"
    --min-os "$MIN_OS"
    --artifact "setup=$SETUP_PATH"
    --key-id "$KEY_ID"
    --key "$SIGNING_KEY"
    --out "$MANIFEST_LOCAL"
  )
  [ -f "$ZIP_PATH" ] && MANIFEST_ARGS+=(--artifact "portable=$ZIP_PATH")
  MANIFEST_ARGS+=(--rollout "$ROLLOUT_PERCENT")
  if [ "$MANDATORY_ON" = "1" ]; then
    MANIFEST_ARGS+=(--mandatory --mandatory-reason "$MANDATORY_REASON")
    [ -n "$MANDATORY_DEADLINE" ] && MANIFEST_ARGS+=(--mandatory-deadline "$MANDATORY_DEADLINE")
  fi
  [ -n "$RELEASE_NOTES_URL" ] && MANIFEST_ARGS+=(--notes-url "$RELEASE_NOTES_URL")
  [ -s "$MANIFEST_LOCAL" ] && MANIFEST_ARGS+=(--prev "$MANIFEST_LOCAL")

  echo ""
  echo "===== ① 生成 manifest.json（v2）"
  python3 "$MANIFEST_V2_PY" "${MANIFEST_ARGS[@]}"
  apply_rollout_whitelist "$MANIFEST_LOCAL"

  # ---- ② 本地验签 ----
  echo ""
  echo "===== ② 本地验签"
  VERIFY_ARGS=(--manifest "$MANIFEST_LOCAL" --pub "$SIGNING_PUB" --artifact "setup=$SETUP_PATH")
  [ -f "$ZIP_PATH" ] && VERIFY_ARGS+=(--artifact "portable=$ZIP_PATH")
  python3 "$MANIFEST_V2_PY" verify "${VERIFY_ARGS[@]}"
}

guard_windows_manifest() {
  # ---- ③ 发布门禁（三仓库共用 tools/release/guard.py，v2 规则）----
  GUARD_PY="${GUARD_PY:-$REPO_ROOT/tools/release/guard.py}"
  GUARD_ARGS=(
    --product xiaotu --kind win --channel "$CHANNEL"
    --file "$SETUP_PATH" --name "$V2_SETUP_NAME"
    --manifest "$MANIFEST_LOCAL" --pub "$SIGNING_PUB" --build "$BUILD"
  # 注：guard.py 已移除 --schema 参数（argparse 无此选项），强制 v2
  )
  if [ -f "$ZIP_PATH" ]; then
    GUARD_ARGS+=(--zip "$ZIP_PATH" --zip-name "$V2_ZIP_NAME")
  fi
  [ "$OSS_SKIP" = "true" ] && GUARD_ARGS+=(--offline)
  echo ""
  echo "===== ③ 发布门禁"
  python3 "$GUARD_PY" preflight "${GUARD_ARGS[@]}"
}
