#!/usr/bin/env bash
# publish_macos.sh 的阶段实现：由主脚本 source，共享同一 shell 的全局参数与
# set -euo pipefail；不要直接执行。

run_notes_only() {
# ---- 仅补发说明页：上传 notes + resign 重签清单，不碰 dmg / appcast ----
if [ "$NOTES_ONLY" = "true" ]; then
  echo ""
  echo "===== 仅补发说明页"
  NOTES_VERSION="${NOTES_VERSION:-$VERSION}"
  if [ -n "${RELEASE_NOTES_FILE:-}" ]; then
    NOTES_FILE="$RELEASE_NOTES_FILE"
  else
    NOTES_FILE="$(resolve_notes_file "$NOTES_VERSION" || true)"
    [ -z "$NOTES_FILE" ] && NOTES_FILE="$REPO_ROOT/docs/release-notes-$NOTES_VERSION.html"
  fi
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
  python3 "$MANIFEST_V2_PY" resign --manifest "$LIVE" --key "$SIGNING_KEY" \
    --notes-url "$NOTES_URL" --platform all --out "$SIGNED"
  python3 "$MANIFEST_V2_PY" verify --manifest "$SIGNED" --pub "$SIGNING_PUB"

  if [ "$OSS_SKIP" != "true" ]; then
    echo "上传发行说明 → ${PRODUCT_DIR}/release-notes-${NOTES_VERSION}.html"
    oss_upload "$NOTES_FILE" "${PRODUCT_DIR}/release-notes-${NOTES_VERSION}.html" \
      "public, max-age=3600" "text/html; charset=utf-8"
    echo "上传 manifest.json → $MANIFEST_KEY"
    oss_upload "$SIGNED" "$MANIFEST_KEY" "no-cache, max-age=60" "application/json"
  else
    echo "[dry-run] 未上传；已生成 $SIGNED"
  fi
  echo "完成：仅补发说明页，dmg / appcast 未改动"
  exit 0
fi
}

build_macos_manifest() {
# ---- ① 生成 manifest.json（v2，Ed25519 签名）----
MANIFEST_ARGS=(
  generate
  --product "$PRODUCT"
  --channel "$CHANNEL"
  --platform macos
  --version "$VERSION"
  --build "$BUILD"
  --min-os "$MIN_OS"
  --artifact "dmg=$DMG_PATH"
  --key-id "$KEY_ID"
  --key "$SIGNING_KEY"
  --out "$MANIFEST_LOCAL"
)
if [ "$MANDATORY_ON" = "1" ]; then
  MANIFEST_ARGS+=(--mandatory --mandatory-reason "$MANDATORY_REASON" \
    --mandatory-deadline "$MANDATORY_DEADLINE")
fi
MANIFEST_ARGS+=(--rollout "$ROLLOUT_PERCENT")
[ -n "$RELEASE_NOTES_URL" ] && MANIFEST_ARGS+=(--notes-url "$RELEASE_NOTES_URL")
[ -s "$MANIFEST_LOCAL" ] && MANIFEST_ARGS+=(--prev "$MANIFEST_LOCAL")

echo ""
echo "===== ① 生成 manifest.json（v2）"
python3 "$MANIFEST_V2_PY" "${MANIFEST_ARGS[@]}"

# 灰度白名单：与 rollout_percent 一起写进已签名清单（服务端与壳读同一份）。
# 文件不存在表示本次不带白名单；改名单后必须重签并重新上传清单。
ROLLOUT_WHITELIST_FILE="${ROLLOUT_WHITELIST_FILE:-$REPO_ROOT/deploy/rollout_whitelist.txt}"
if [ -s "$ROLLOUT_WHITELIST_FILE" ]; then
  echo "写入灰度白名单：$ROLLOUT_WHITELIST_FILE"
  python3 "$REPO_ROOT/tools/package/manifest_whitelist.py" \
    --manifest "$MANIFEST_LOCAL" --key "$SIGNING_KEY" \
    --file "$ROLLOUT_WHITELIST_FILE" --platform macos --out "$MANIFEST_LOCAL"
fi

# ---- ② 生成 appcast.xml（Sparkle 专用，不在 v2 范围）----
APPCAST_ARGS=(
  generate
  --file "$DMG_PATH"
  --version "$VERSION"
  --build "$BUILD"
  --url "$DMG_PUBLIC_URL"
  --platform macos
  --channel "$CHANNEL"
  --schema-min "$SCHEMA_MIN"
  --schema-max "$SCHEMA_MAX"
  --api-min "$API_MIN"
  --api-max "$API_MAX"
  --rollout 100
  --key-id "$KEY_ID"
  --key "$SIGNING_KEY"
  --out "$STAGE/latest.json"
  --appcast "$APPCAST_LOCAL"
  --published-at "$PUBLISHED_AT"
)
if [ "$MANDATORY_ON" = "1" ]; then
  APPCAST_ARGS+=(--mandatory --reason "$MANDATORY_REASON" --deadline "$MANDATORY_DEADLINE")
fi
[ -n "$RELEASE_NOTES_URL" ] && APPCAST_ARGS+=(--release-notes-url "$RELEASE_NOTES_URL")

echo ""
echo "===== ② 生成 appcast.xml（latest.json 仅为其副产物，不上传）"
"$VENV_PY" "$REPO_ROOT/tools/package/update_manifest.py" "${APPCAST_ARGS[@]}"

# ---- ③ 本地验签（上传前的双重保险）----
echo ""
echo "===== ③ 本地验签"
python3 "$MANIFEST_V2_PY" verify \
  --manifest "$MANIFEST_LOCAL" --pub "$SIGNING_PUB" --artifact "dmg=$DMG_PATH"

MANIFEST_KEY_ID="$($VENV_PY -c "import json;print(json.load(open('$MANIFEST_LOCAL'))['key_id'])")"
echo "  key_id=$MANIFEST_KEY_ID"

# ---- ④ 发布门禁（三仓库共用 tools/release/guard.py，v2 规则）----
GUARD_PY="${GUARD_PY:-$REPO_ROOT/tools/release/guard.py}"
GUARD_ARGS=(
  --product xiaotu --kind mac --channel "$CHANNEL"
  --file "$DMG_PATH" --name "$V2_DMG_NAME"
  --manifest "$MANIFEST_LOCAL" --pub "$SIGNING_PUB"
# 注：guard.py 已移除 --schema 参数（argparse 无此选项），强制 v2
)
[ "$OSS_SKIP" = "true" ] && GUARD_ARGS+=(--offline)
echo ""
echo "===== ④ 发布门禁"
python3 "$GUARD_PY" preflight "${GUARD_ARGS[@]}"

}

upload_and_verify_macos_release() {
# ---- ⑤ 上传 dmg + manifest.json + appcast.xml ----
if [ "$OSS_SKIP" != "true" ]; then
  echo ""
  echo "===== ⑤ 上传"
  if [ -n "$RELEASE_NOTES_FILE" ]; then
    oss_upload "$RELEASE_NOTES_FILE" "$NOTES_KEY" \
      "public, max-age=3600" "text/html; charset=utf-8"
  fi
  oss_upload "$DMG_PATH" "$DMG_KEY" \
    "public, max-age=31536000, immutable" "application/octet-stream"
  oss_upload "$MANIFEST_LOCAL" "$MANIFEST_KEY" \
    "no-cache, max-age=60" "application/json"
  oss_upload "$APPCAST_LOCAL" "$APPCAST_KEY" \
    "no-cache, max-age=60" "application/rss+xml"
else
  echo ""
  echo "===== ⑤ [dry-run] 将上传 $DMG_KEY + $MANIFEST_KEY + $APPCAST_KEY"
  [ -n "$RELEASE_NOTES_FILE" ] && echo "===== ⑤ [dry-run] 将上传 $NOTES_KEY"
fi

# ---- ⑥ purge CDN ----
if [ "$OSS_SKIP" != "true" ]; then
  if [ "$PURGE" = "true" ]; then
    echo ""
    echo "===== ⑥ purge CDN 缓存"
    purge_urls=("$DMG_PUBLIC_URL" "$MANIFEST_PUBLIC" "$APPCAST_PUBLIC")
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
    echo "  CDN purge 完成，1 分钟内全网生效"
  else
    echo ""
    echo "===== ⑥ 跳过 purge（PURGE=false）"
    echo "  提醒：新 manifest 最多 1 分钟后自动生效"
  fi
fi

# ---- ⑦ 预热 CDN ----
# 发布后主动下载一次新包，让边缘节点先缓存，避免首个用户吃冷启动（香港节点尤其明显）。
if [ "$OSS_SKIP" != "true" ] && [ "$WARMUP" = "true" ]; then
  echo ""
  echo "===== ⑦ 预热 CDN（下载一次新包写入边缘缓存）"
  if command -v curl >/dev/null 2>&1; then
    WARM_ERR="$(mktemp)"
    set +e
    WARM_RESULT="$(curl -sS -L -o /dev/null --max-time "$WARM_TIMEOUT" \
      -w '%{http_code} %{size_download} %{speed_download} %{time_total}' \
      "$DMG_PUBLIC_URL" 2>"$WARM_ERR")"
    WARM_RC=$?
    set -e
    read -r WARM_CODE WARM_BYTES WARM_SPEED WARM_TIME <<<"$WARM_RESULT"
    if [ "$WARM_RC" -eq 0 ] && [ "${WARM_CODE:-0}" = "200" ]; then
      WARM_MBPS="$(awk -v s="${WARM_SPEED:-0}" 'BEGIN{printf "%.2f", s/1048576}')"
      echo "  ✓ 已预热：HTTP $WARM_CODE · $WARM_BYTES 字节 · ${WARM_TIME}s · ${WARM_MBPS} MB/s"
    else
      echo "  ! 预热未完成（curl exit=${WARM_RC}，HTTP ${WARM_CODE:-?}）：$(tr '\n' ' ' <"$WARM_ERR")"
    fi
    rm -f "$WARM_ERR"
  else
    echo "  (未安装 curl，跳过预热)"
  fi
else
  echo ""
  echo "===== ⑦ [跳过] CDN 预热（WARMUP=false 或 dry-run）"
fi

if [ "$OSS_SKIP" != "true" ]; then
  echo ""
  echo "===== ⑧ 线上门禁"
  python3 "$GUARD_PY" verify-live "${GUARD_ARGS[@]}"
fi

}

run_docs_self_check() {
# ---- ⑨ docs 自检：包体实测 + 实现状态巡检 ----
# 教训：设计文档会随时间漂移——包体数值偏离实际、实现状态写着「未实现」但代码早已完成。
# 这一节在发布脚本末尾打印两类提示，提醒发布者核对 docs/。
DOCS_ROOT="$REPO_ROOT/docs"
if [ -d "$DOCS_ROOT" ]; then
  echo ""
  echo "===== ⑨ docs 自检（包体实测 + 实现状态）"

  # 9.1 包体实测
  TECH_DOC="$DOCS_ROOT/进销存技术方案.md"
  if [ -f "$TECH_DOC" ]; then
    DMG_SIZE=$(stat -f%z "$DMG_PATH" 2>/dev/null || stat -c%s "$DMG_PATH" 2>/dev/null || echo "?")
    DMG_MIB=$(python3 -c "print(f'{int($DMG_SIZE)/1024/1024:.2f}')" 2>/dev/null || echo "?")
    TODAY=$(date '+%Y-%m-%d')
    echo "  📦 包体实测（版本 $VERSION / ${TODAY}）"
    echo "     DMG: ${DMG_SIZE}B (${DMG_MIB} MiB)"
    echo "     → 核对 docs/进销存技术方案.md §2.6「当前实测」表是否需要追加新行"
  fi

  # 9.2 实现状态巡检：扫描 docs/ 里出现的「未实现 / 待补 / 缺口 / TODO」字样
  # 这些是技术方案文档里最容易漂移的部分——代码写完了但文档没跟进。
  WATCH_WORDS="未实现|待补|待处理|TODO|FIXME|缺口|缺失|尚未|计划实现"
  HITS=$(grep -rnE "$WATCH_WORDS" "$DOCS_ROOT" \
    --include="*.md" \
    -l 2>/dev/null || true)
  if [ -n "$HITS" ]; then
    echo ""
    echo "  🔍 实现状态巡检（docs/ 中含「未实现/待补/TODO」等字样）"
    while IFS= read -r f; do
      COUNT=$(grep -cE "$WATCH_WORDS" "$f" 2>/dev/null || echo 0)
      REL="${f#$REPO_ROOT/}"
      echo "     $REL ($COUNT 处)"
      grep -nE "$WATCH_WORDS" "$f" 2>/dev/null | head -3 | sed 's/^/       L/'
    done <<< "$HITS"
    echo ""
    echo "     → 发布前核对这些条目的代码现状；已实现的及时改掉，"
    echo "       避免下次再踩「代码写完了文档还说未实现」的坑。"
  else
    echo ""
    echo "  🔍 实现状态巡检：docs/ 未发现待补标记 ✓"
  fi
fi

}

