#!/usr/bin/env bash
# 壳专属 v2 / relayup 清单；由 publish_windows.sh source。

init_shell_update_paths() {
  SHELL_UPDATE_MODE="${SHELL_UPDATE_MODE:-auto}"
  SHELL_ARTIFACT_LOCAL=""
  SHELL_TREE_ARTIFACT_LOCAL=""
  SHELL_MANIFEST_LOCAL=""
  SHELL_RELAYUP_MANIFEST_LOCAL=""
  SHELL_TREE_MANIFEST_LOCAL=""
  SHELL_ARTIFACT_KEY=""
  SHELL_TREE_ARTIFACT_KEY=""
  SHELL_MANIFEST_KEY="$PRODUCT_DIR/updates/$CHANNEL/shell/manifest.json"
  SHELL_RELAYUP_MANIFEST_KEY="$PRODUCT_DIR/updates/$CHANNEL/shell-relayup/manifest.json"
  SHELL_TREE_MANIFEST_KEY="$PRODUCT_DIR/updates/$CHANNEL/shell-relayup-tree/manifest.json"
}

resolve_shell_update_mode() {
  [ "$SHELL_UPDATE_MODE" = "auto" ] || return 0
  if [ -f "$ZIP_PATH" ] && [ -f "$SETUP_PATH" ]; then
    SHELL_UPDATE_MODE="full"
  elif [ -f "$ZIP_PATH" ]; then
    SHELL_UPDATE_MODE="file+tree"
  elif [ -f "$SETUP_PATH" ]; then
    SHELL_UPDATE_MODE="inno"
  else
    SHELL_UPDATE_MODE="skip"
  fi
}

extract_shell_artifact() {
  [ -f "$ZIP_PATH" ] || { echo "SHELL_UPDATE_MODE=$SHELL_UPDATE_MODE 需要绿色包：$ZIP_PATH" >&2; exit 1; }
  SHELL_ARTIFACT_LOCAL="$DIST_DIR/xiaotu-shell-${VERSION}-win64.exe"
  python3 - "$ZIP_PATH" "$SHELL_ARTIFACT_LOCAL" <<'PY_SHELL_EXTRACT'
import sys, zipfile
src, dst = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(src) as zf:
    names = [n for n in zf.namelist() if n.replace("\\", "/").endswith("/xiaotu-shell.exe")]
    if not names:
        names = [n for n in zf.namelist() if n.replace("\\", "/") == "xiaotu-shell.exe"]
    if len(names) != 1:
        raise SystemExit(f"绿色包内应恰好有一个 xiaotu-shell.exe，实际 {names}")
    with zf.open(names[0]) as fin, open(dst, "wb") as fout:
        fout.write(fin.read())
PY_SHELL_EXTRACT
  SHELL_ARTIFACT_KEY="$PRODUCT_DIR/xiaotu-shell-${VERSION}-win64.exe"
}

generate_shell_relayup_feed() {
  SHELL_RELAYUP_MANIFEST_LOCAL="$DIST_DIR/shell-relayup/manifest.json"
  python3 "$REPO_ROOT/tools/release/relayup_manifest.py" generate \
    --version "$VERSION" --build "$BUILD" --channel "$CHANNEL" \
    --artifact "$SHELL_ARTIFACT_LOCAL" \
    --artifact-url "$CDN_DOMAIN/$SHELL_ARTIFACT_KEY" \
    --key "$SIGNING_KEY" --pub "$SIGNING_PUB" \
    --out-dir "$DIST_DIR/shell-relayup"
  python3 "$REPO_ROOT/tools/release/relayup_manifest.py" verify \
    --manifest "$SHELL_RELAYUP_MANIFEST_LOCAL" \
    --pub "$SIGNING_PUB" --artifact "$SHELL_ARTIFACT_LOCAL"
}

prepare_shell_tree() {
  SHELL_TREE_ARTIFACT_LOCAL="$DIST_DIR/xiaotu-shell-${VERSION}-win64-tree.zip"
  SHELL_TREE_ARTIFACT_KEY="$PRODUCT_DIR/xiaotu-shell-${VERSION}-win64-tree.zip"
  python3 "$REPO_ROOT/tools/release/make_tree_zip.py" \
    --src "$ZIP_PATH" --out "$SHELL_TREE_ARTIFACT_LOCAL"
  SHELL_TREE_MANIFEST_LOCAL="$DIST_DIR/shell-relayup-tree/manifest.json"
  python3 "$REPO_ROOT/tools/release/relayup_manifest.py" generate \
    --version "$VERSION" --build "$BUILD" --channel "$CHANNEL" \
    --artifact "$SHELL_TREE_ARTIFACT_LOCAL" --archive \
    --artifact-url "$CDN_DOMAIN/$SHELL_TREE_ARTIFACT_KEY" \
    --key "$SIGNING_KEY" --pub "$SIGNING_PUB" \
    --out-dir "$DIST_DIR/shell-relayup-tree"
  python3 "$REPO_ROOT/tools/release/relayup_manifest.py" verify \
    --manifest "$SHELL_TREE_MANIFEST_LOCAL" \
    --pub "$SIGNING_PUB" --artifact "$SHELL_TREE_ARTIFACT_LOCAL" --archive
  SHELL_ARTIFACTS+=("shell-tree=$SHELL_TREE_ARTIFACT_LOCAL")
}

generate_shell_manifest() {
  SHELL_MANIFEST_LOCAL="$DIST_DIR/shell/manifest.json"
  SHELL_MANIFEST_ARGS=(generate --product "$PRODUCT" --channel "$CHANNEL"
    --platform windows --version "$VERSION" --build "$BUILD" --min-os "$MIN_OS")
  for _artifact in "${SHELL_ARTIFACTS[@]}"; do
    SHELL_MANIFEST_ARGS+=(--artifact "$_artifact")
  done
  SHELL_MANIFEST_ARGS+=(--key-id "$KEY_ID" --key "$SIGNING_KEY"
    --out "$SHELL_MANIFEST_LOCAL" --rollout "${ROLLOUT_PERCENT:-100}")
  [ -n "$RELEASE_NOTES_URL" ] && SHELL_MANIFEST_ARGS+=(--notes-url "$RELEASE_NOTES_URL")
  python3 "$REPO_ROOT/tools/release/manifest_v2.py" "${SHELL_MANIFEST_ARGS[@]}"
  apply_rollout_whitelist "$SHELL_MANIFEST_LOCAL"
  for _artifact in "${SHELL_ARTIFACTS[@]}"; do
    python3 "$REPO_ROOT/tools/release/manifest_v2.py" verify \
      --manifest "$SHELL_MANIFEST_LOCAL" --pub "$SIGNING_PUB" --artifact "$_artifact"
  done
}

prepare_shell_file_mode() {
  extract_shell_artifact
  generate_shell_relayup_feed
  if [ "$SHELL_UPDATE_MODE" = "full" ]; then
    # 全量发布不给安装版 shell 选项：安装版回落到 setup（Inno 全量）。
    SHELL_ARTIFACTS=("setup=$SETUP_PATH")
  else
    SHELL_ARTIFACTS=("shell=$SHELL_ARTIFACT_LOCAL")
  fi
  if [ "$SHELL_UPDATE_MODE" = "file+tree" ] || [ "$SHELL_UPDATE_MODE" = "full" ]; then
    prepare_shell_tree
  fi
  generate_shell_manifest
}

prepare_shell_inno_mode() {
  [ -f "$SETUP_PATH" ] || { echo "SHELL_UPDATE_MODE=inno 需要安装包：$SETUP_PATH" >&2; exit 1; }
  SHELL_MANIFEST_LOCAL="$DIST_DIR/shell/manifest.json"
  SHELL_MANIFEST_ARGS=(generate --product "$PRODUCT" --channel "$CHANNEL"
    --platform windows --version "$VERSION" --build "$BUILD" --min-os "$MIN_OS"
    --artifact "setup=$SETUP_PATH" --key-id "$KEY_ID"
    --key "$SIGNING_KEY" --out "$SHELL_MANIFEST_LOCAL"
    --rollout "${ROLLOUT_PERCENT:-100}")
  [ -n "$RELEASE_NOTES_URL" ] && SHELL_MANIFEST_ARGS+=(--notes-url "$RELEASE_NOTES_URL")
  python3 "$REPO_ROOT/tools/release/manifest_v2.py" "${SHELL_MANIFEST_ARGS[@]}"
  apply_rollout_whitelist "$SHELL_MANIFEST_LOCAL"
  python3 "$REPO_ROOT/tools/release/manifest_v2.py" verify \
    --manifest "$SHELL_MANIFEST_LOCAL" --pub "$SIGNING_PUB" \
    --artifact "setup=$SETUP_PATH"
}

prepare_shell_updates() {
  init_shell_update_paths
  [ "$NOTES_ONLY" != "true" ] || return 0
  resolve_shell_update_mode
  case "$SHELL_UPDATE_MODE" in
    file|file+tree|full) prepare_shell_file_mode ;;
    inno) prepare_shell_inno_mode ;;
    skip) echo "[shell] SHELL_UPDATE_MODE=skip：本次不发布壳更新清单" ;;
    *)
      echo "SHELL_UPDATE_MODE 必须是 full / file / file+tree / inno / skip：$SHELL_UPDATE_MODE" >&2
      exit 1
      ;;
  esac
}
