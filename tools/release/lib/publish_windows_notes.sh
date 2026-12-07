#!/usr/bin/env bash
# NOTES_ONLY 分支：线上清单拉取、重签、说明页与清单上传。

run_notes_only() {
  [ "$NOTES_ONLY" = "true" ] || return 0
  echo ""
  echo "===== 仅补发说明页"
  NOTES_VERSION="${NOTES_VERSION:-$VERSION}"
  NOTES_FILE="${RELEASE_NOTES_FILE:-$REPO_ROOT/docs/release-notes-$NOTES_VERSION.html}"
  [ -f "$NOTES_FILE" ] || { echo "发行说明不存在：$NOTES_FILE" >&2; exit 1; }
  NOTES_URL="${RELEASE_NOTES_URL:-$CDN_DOMAIN/$PRODUCT_DIR/release-notes-$NOTES_VERSION.html}"
  case "$NOTES_URL" in
    http://*|https://*) ;;
    *) echo "RELEASE_NOTES_URL 必须是绝对 http(s) 地址：$NOTES_URL" >&2; exit 2 ;;
  esac

  LIVE="$STAGE/manifest-live.json"
  echo "拉取线上清单：$CDN_DOMAIN/$MANIFEST_KEY"
  curl -fsSL "$CDN_DOMAIN/$MANIFEST_KEY" -o "$LIVE" \
    || { echo "拉取线上清单失败：$CDN_DOMAIN/$MANIFEST_KEY" >&2; exit 1; }
  python3 - "$LIVE" "$NOTES_VERSION" <<'PY_CHECK_EOF'
import json, sys
body = json.load(open(sys.argv[1], encoding="utf-8"))
want = sys.argv[2]
versions = {k: v.get("version") for k, v in body.get("platforms", {}).items()}
if not versions or set(versions.values()) != {want}:
    sys.exit(f"线上清单版本 {versions} 与 NOTES_VERSION={want} 不一致，已中止")
print(f"  线上清单版本：{want}（{', '.join(sorted(versions))}）")
PY_CHECK_EOF

  SIGNED="$DIST_DIR/manifest.json"
  echo "重签清单：notes_url=${NOTES_URL}（platform=all）"
  python3 "$REPO_ROOT/tools/release/manifest_v2.py" resign --manifest "$LIVE" \
    --key "$SIGNING_KEY" --notes-url "$NOTES_URL" --platform all --out "$SIGNED"
  python3 "$REPO_ROOT/tools/release/manifest_v2.py" verify --manifest "$SIGNED" --pub "$SIGNING_PUB"

  if [ "$OSS_SKIP" != "true" ]; then
    echo "上传发行说明 → ${PRODUCT_DIR}/release-notes-${NOTES_VERSION}.html"
    oss_upload "$NOTES_FILE" "${PRODUCT_DIR}/release-notes-${NOTES_VERSION}.html" \
      "public, max-age=3600" "text/html; charset=utf-8"
    echo "上传 manifest.json → $MANIFEST_KEY"
    oss_upload "$SIGNED" "$MANIFEST_KEY" "no-cache, max-age=60" "application/json"
  else
    echo "[dry-run] 未上传；已生成 $SIGNED"
  fi
  echo "完成：仅补发说明页，安装包 / 绿色包未改动"
  exit 0
}
