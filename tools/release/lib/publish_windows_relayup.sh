#!/usr/bin/env bash
# relayup 单文件服务端清单；由 publish_windows.sh source。

prepare_relayup() {
  RELAYUP_ENABLE="${RELAYUP_ENABLE:-auto}"
  RELAYUP_ARTIFACT_LOCAL=""
  RELAYUP_MANIFEST_LOCAL=""
  RELAYUP_ARTIFACT_KEY=""
  RELAYUP_MANIFEST_KEY=""
  if [ "$RELAYUP_ENABLE" = "false" ] || [ "$NOTES_ONLY" = "true" ]; then
    return 0
  fi

  RELAYUP_ARTIFACT_LOCAL="$DIST_DIR/xiaotu-server-${VERSION}-win64.exe"
  RELAYUP_READY=0
  if [ -n "${RELAYUP_ARTIFACT:-}" ]; then
    cp -f "$RELAYUP_ARTIFACT" "$RELAYUP_ARTIFACT_LOCAL"
    RELAYUP_READY=1
  elif [ -f "$ZIP_PATH" ]; then
    python3 - "$ZIP_PATH" "$RELAYUP_ARTIFACT_LOCAL" <<'PY_RELAYUP_EXTRACT'
import sys, zipfile
src, dst = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(src) as zf:
    names = [n for n in zf.namelist() if n.replace("\\", "/").endswith("/xiaotu-server.exe")]
    if not names:
        names = [n for n in zf.namelist() if n.replace("\\", "/") == "xiaotu-server.exe"]
    if len(names) != 1:
        raise SystemExit(f"绿色包内应恰好有一个 xiaotu-server.exe，实际 {names}")
    with zf.open(names[0]) as fin, open(dst, "wb") as fout:
        fout.write(fin.read())
PY_RELAYUP_EXTRACT
    RELAYUP_READY=1
  elif [ -f "$REPO_ROOT/build/windows/server/xiaotu-server.exe" ]; then
    cp -f "$REPO_ROOT/build/windows/server/xiaotu-server.exe" "$RELAYUP_ARTIFACT_LOCAL"
    RELAYUP_READY=1
  elif [ "$RELAYUP_ENABLE" = "true" ]; then
    echo "启用 relayup 清单但找不到 xiaotu-server.exe：请提供 RELAYUP_ARTIFACT 或绿色包。" >&2
    exit 1
  else
    echo "[relayup] 未提供绿色包 / RELAYUP_ARTIFACT，跳过新清单（RELAYUP_ENABLE=auto）"
  fi

  if [ "$RELAYUP_READY" = "1" ]; then
    [ -f "$RELAYUP_ARTIFACT_LOCAL" ] || { echo "relayup 产物不存在：$RELAYUP_ARTIFACT_LOCAL" >&2; exit 1; }
    RELAYUP_ARTIFACT_KEY="$PRODUCT_DIR/xiaotu-server-${VERSION}-win64.exe"
    RELAYUP_MANIFEST_KEY="$PRODUCT_DIR/updates/$CHANNEL/relayup/manifest.json"
    RELAYUP_MANIFEST_LOCAL="$DIST_DIR/relayup/manifest.json"
    python3 "$REPO_ROOT/tools/release/relayup_manifest.py" generate \
      --version "$VERSION" --build "$BUILD" --channel "$CHANNEL" \
      --artifact "$RELAYUP_ARTIFACT_LOCAL" \
      --artifact-url "$CDN_DOMAIN/$RELAYUP_ARTIFACT_KEY" \
      --key "$SIGNING_KEY" --pub "$SIGNING_PUB" \
      --out-dir "$DIST_DIR/relayup"
    python3 "$REPO_ROOT/tools/release/relayup_manifest.py" verify \
      --manifest "$RELAYUP_MANIFEST_LOCAL" \
      --pub "$SIGNING_PUB" --artifact "$RELAYUP_ARTIFACT_LOCAL"
  fi
}
