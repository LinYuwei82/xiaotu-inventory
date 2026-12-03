#!/usr/bin/env bash
# 小兔在线 · Windows 清单发布脚本（更新清单 Schema v2）
#
# 输入 Windows 安装包（setup.exe）+ 可选绿色包 → 生成 Ed25519 签名的 manifest.json（v2）
# → 上传 dl.xiaotu.online → purge CDN。
# macOS 用 publish_macos.sh（dmg + appcast）；Windows 没有 appcast，只发清单。
#
# 目录结构（与壳里写死的清单地址一致）：
#   oss://<bucket>/xiaotu/xiaotu-<ver>-win64-setup.exe            ← 长缓存 / immutable（v2 命名）
#   oss://<bucket>/xiaotu/xiaotu-<ver>-win64-portable.zip         ← 存在时一并上传
#   oss://<bucket>/xiaotu/updates/<channel>/manifest.json         ← 60 秒缓存（v2 清单）
#
# 本地产物名仍为 Windows 构建输出（xiaotu-inventory-*），上传时按 v2 规则改名。
# v1 清单（latest.json / windows.json）已于 2026-11-18 全量删除；
# 本脚本只生成 manifest.json（v2）。
#
# 重要：BUILD 必须与打包时写进 exe 的构建号完全一致。
# 壳的更新判定是「version 相同且 platforms.windows.build <= 当前 build → 无更新」；如果清单里的 build
# 与安装包内的 build 不一致，客户端会反复提示更新。打包机在 Windows 上执行
#   cmake --preset windows-release -DXIAOTU_RELEASE_BUILD=ON -DXIAOTU_BUILD=<BUILD>
#   set XIAOTU_BUILD=<BUILD> & cmake -S shell\win -B shell\win\build -DXIAOTU_RELEASE_BUILD=ON ...
# 然后从 build.ninja 的 DEFINES 里确认两处都是同一个 <BUILD> 再发布。
#
# 凭据与签名私钥：与 publish_macos.sh 相同（私钥只在 Mac 上）：
#   ~/.config/xiaotu-updates/update_signing_2026.pem
#   ~/.config/xiaotu-updates/oss-credentials.env（600 权限）
#
# 用法：
#   BUILD=<tag 序号> OSS_BUCKET=xxx OSS_REGION=cn-hangzhou PRODUCT=xiaotu tools/release/publish_windows.sh
#
#   # 只本地生成 + 验签，不碰 OSS
#   OSS_SKIP=true BUILD=<tag 序号> tools/release/publish_windows.sh
#
#   # 安装包不在默认位置时显式指定
#   SETUP_PATH=/tmp/xiaotu-inventory-<版本>-win64-setup.exe BUILD=<tag 序号> tools/release/publish_windows.sh
#
#   # 发行说明：docs/release-notes-<版本>.html 存在时自动上传并写入 notes_url，
#   # 也可显式指定文件或直接给外链地址
#   RELEASE_NOTES_FILE=docs/其他说明.html BUILD=... tools/release/publish_windows.sh
#   RELEASE_NOTES_URL=https://... BUILD=... tools/release/publish_windows.sh
#
#   # 只补发说明页并重签清单：不需要安装包与 BUILD（可用 NOTES_VERSION 指定历史版本）
#   NOTES_ONLY=true tools/release/publish_windows.sh
#
#   # 灰度 / 强制更新（可选，默认全量 + 非强制；与 Mote / DevCard 同一口径）
#   ROLLOUT_PERCENT=10 BUILD=... tools/release/publish_windows.sh
#   MANDATORY=true MANDATORY_REASON=SECURITY BUILD=... tools/release/publish_windows.sh

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$REPO_ROOT"

# 本地产物与清单统一落在仓库根 dist/；测试可用 DIST_DIR 指向临时目录做隔离
DIST_DIR="${DIST_DIR:-$REPO_ROOT/dist}"
mkdir -p "$DIST_DIR"

VERSION="$(tr -d '[:space:]' < "$REPO_ROOT/VERSION.txt" 2>/dev/null)"
[ -n "$VERSION" ] || { echo "无法从仓库根 VERSION 文件读取版本号。" >&2; exit 1; }

usage() {
  sed -n '2,/^$/p' "$0" | sed 's/^# \{0,1\}//'
}
case "${1:-}" in -h|--help) usage; exit 0 ;; "") ;;
  *) echo "未知参数：$1（用 --help 查看用法）" >&2; exit 2 ;; esac

# ---- 核心参数 ----
PRODUCT="${PRODUCT:-xiaotu}"
PRODUCT_DIR="$PRODUCT"   # OSS 对象键前缀（windows.json 时代沿用名）
case "$PRODUCT" in
  xiaotu) ;;
  devcard|mote)
    echo "PRODUCT=$PRODUCT 已迁出本仓库：DevCard 用 dev_card_cpp/tools/release/publish_windows.ps1，Mote 用 mote/tools/release/publish_windows.sh" >&2
    exit 1 ;;
  *) echo "PRODUCT 必须是 xiaotu" >&2; exit 1 ;;
esac

OSS_BUCKET="${OSS_BUCKET:-}"
OSS_REGION="${OSS_REGION:-}"
CDN_DOMAIN="${CDN_DOMAIN:-https://dl.xiaotu.online}"
OSS_SKIP="${OSS_SKIP:-false}"
# 只补发发行说明并重签清单：不要求安装包、BUILD 与绿色包。
NOTES_ONLY="${NOTES_ONLY:-false}"

# ---- OSS 凭据文件：环境变量优先，其次仓库外 600 权限的凭据文件 ----
OSS_CRED_FILE="${OSS_CRED_FILE:-$HOME/.config/xiaotu-updates/oss-credentials.env}"
# 兼容只有 .env 的环境（内容为 export KEY=VALUE）
if [ ! -f "$OSS_CRED_FILE" ] && [ -f "$HOME/.config/xiaotu-updates/.env" ]; then
  OSS_CRED_FILE="$HOME/.config/xiaotu-updates/.env"
fi

cred_value() {  # cred_value <文件> <键名>
  sed -n "s/^[[:space:]]*\(export[[:space:]]\{1,\}\)\{0,1\}$2[[:space:]]*=[[:space:]]*//p" "$1" | tail -1 \
    | tr -d '\r' | sed -e 's/^"//' -e 's/"$//' -e "s/^'//" -e "s/'$//"
}

# 桶名 / 区域也允许写在凭据文件里，省去每次手工 export
if [ -z "$OSS_BUCKET" ] && [ -f "$OSS_CRED_FILE" ]; then
  OSS_BUCKET="$(cred_value "$OSS_CRED_FILE" OSS_BUCKET)"
fi
if [ -z "$OSS_REGION" ] && [ -f "$OSS_CRED_FILE" ]; then
  OSS_REGION="$(cred_value "$OSS_CRED_FILE" OSS_REGION)"
fi

if [ "$OSS_SKIP" != "true" ]; then
  if [ -z "$OSS_BUCKET" ] || [ -z "$OSS_REGION" ]; then
    echo "缺少必填：OSS_BUCKET / OSS_REGION" >&2
    echo "需要 OSS_ACCESS_KEY_ID / OSS_ACCESS_KEY_SECRET 环境变量" >&2
    echo "如需只跑本地生成验证：OSS_SKIP=true tools/release/publish_windows.sh" >&2
    exit 1
  fi
  case "$CDN_DOMAIN" in https://*|http://*) ;;
    *) echo "CDN_DOMAIN 必须以 http(s):// 开头" >&2; exit 1 ;; esac
else
  echo "[dry-run] OSS_SKIP=true：跳过 OSS 上传与 purge"
fi

CHANNEL="${CHANNEL:-stable}"
case "$CHANNEL" in stable|beta) ;; *) echo "CHANNEL 必须是 stable/beta" >&2; exit 1 ;; esac

# 构建号：NOTES_ONLY 模式不需要；CI 由 release tag 解析传入（build = tag 序号，可为 1 位），
# 本地缺省时用 gen_build.py 生成（仅开发用），也可用户显式传 BUILD。
if [ "$NOTES_ONLY" != "true" ]; then
  if [ -n "${BUILD:-}" ]; then
    [[ "$BUILD" =~ ^[0-9]+$ ]] || { echo "用户显式传的 BUILD 非法：$BUILD" >&2; exit 1; }
  else
    BUILD="$(python3 "$REPO_ROOT/tools/release/gen_build.py" \
      --product xiaotu --repo-root "$REPO_ROOT")" || {
      echo "gen_build.py 失败，无法生成构建号" >&2; exit 1; }
    echo "build：${BUILD}（来源 gen_build.py）"
  fi
fi

DEFAULT_SETUP="$DIST_DIR/xiaotu-inventory-$VERSION-win64-setup.exe"
SETUP_PATH="${SETUP_PATH:-$DEFAULT_SETUP}"
if [ "$NOTES_ONLY" != "true" ]; then
  [ -f "$SETUP_PATH" ] || { echo "安装包不存在：$SETUP_PATH" >&2; exit 1; }
fi

# 绿色包（zip）由 Windows 构建产出；存在就一并发布并写进清单，
# 下载页的绿色包行才有数据可同步（没有时清单只描述安装包）。
DEFAULT_ZIP="$DIST_DIR/xiaotu-inventory-$VERSION-win64.zip"
ZIP_PATH="${ZIP_PATH:-$DEFAULT_ZIP}"
ZIP_KEY=""
ZIP_PUBLIC_URL=""
ZIP_SIZE=""
ZIP_SHA256=""
if [ -f "$ZIP_PATH" ]; then
  ZIP_SIZE="$(stat -f %z "$ZIP_PATH" 2>/dev/null || stat -c %s "$ZIP_PATH")"
  ZIP_SHA256="$(shasum -a 256 "$ZIP_PATH" | awk '{print $1}')"
fi

# 清单里的下载地址由 v2 命名规则推导（本地文件名可以保持构建输出不变，远端按 v2 改名）。
EXPECTED_NAME="xiaotu-inventory-$VERSION-win64-setup.exe"
if [ "$NOTES_ONLY" != "true" ]; then
ACTUAL_NAME="$(basename "$SETUP_PATH")"
if [ "$ACTUAL_NAME" != "$EXPECTED_NAME" ]; then
  echo "安装包文件名不符合构建输出规范：$ACTUAL_NAME" >&2
  echo "必须命名为 ${EXPECTED_NAME}（版本号从它推导）。" >&2
  echo "可先改名或放到 dist/$EXPECTED_NAME 再重试。" >&2
  exit 1
fi
fi

# v2 安装包命名：<product>-<version>-<os>-<arch>-<type>.<ext>（见更新清单Schema-v2.md 第七节）
V2_SETUP_NAME="xiaotu-${VERSION}-win64-setup.exe"
V2_ZIP_NAME="xiaotu-${VERSION}-win64-portable.zip"

DEFAULT_KEY="$HOME/.config/xiaotu-updates/update_signing_2026.pem"
SIGNING_KEY="${SIGNING_KEY:-$DEFAULT_KEY}"
[ -f "$SIGNING_KEY" ] || {
  echo "签名私钥不存在：$SIGNING_KEY" >&2
  echo "私钥只在打包/签名机上；Windows 发布请在 Mac 上执行本脚本。" >&2; exit 1; }
SIGNING_PUB="${SIGNING_KEY%.pem}.pub.pem"
[ -f "$SIGNING_PUB" ] || { echo "公钥不存在：$SIGNING_PUB" >&2; exit 1; }

# ---- relayup 清单：旧清单继续给旧更新器，新清单给 1.0.33 起随包分发的 relayup ----
RELAYUP_ENABLE="${RELAYUP_ENABLE:-auto}"
RELAYUP_ARTIFACT_LOCAL=""
RELAYUP_MANIFEST_LOCAL=""
RELAYUP_SIG_LOCAL=""
RELAYUP_ARTIFACT_KEY=""
RELAYUP_MANIFEST_KEY=""
RELAYUP_SIG_KEY=""
if [ "$RELAYUP_ENABLE" != "false" ] && [ "$NOTES_ONLY" != "true" ]; then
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
    RELAYUP_SIG_KEY="$PRODUCT_DIR/updates/$CHANNEL/relayup/manifest.json.sig"
    RELAYUP_MANIFEST_LOCAL="$DIST_DIR/relayup/manifest.json"
    RELAYUP_SIG_LOCAL="$DIST_DIR/relayup/manifest.json.sig"
    python3 "$REPO_ROOT/tools/release/relayup_manifest.py" generate \
      --version "$VERSION" --build "$BUILD" --channel "$CHANNEL" \
      --artifact "$RELAYUP_ARTIFACT_LOCAL" \
      --artifact-url "$CDN_DOMAIN/$RELAYUP_ARTIFACT_KEY" \
      --signature-url "manifest.json.sig" \
      --key "$SIGNING_KEY" --pub "$SIGNING_PUB" \
      --out-dir "$DIST_DIR/relayup"
    python3 "$REPO_ROOT/tools/release/relayup_manifest.py" verify \
      --manifest "$RELAYUP_MANIFEST_LOCAL" --signature "$RELAYUP_SIG_LOCAL" \
      --pub "$SIGNING_PUB" --artifact "$RELAYUP_ARTIFACT_LOCAL"
  fi
fi

KEY_ID="${KEY_ID:-2026-11}"
MIN_OS="${MIN_OS:-10.0}"
RELEASE_NOTES_URL="${RELEASE_NOTES_URL:-}"
RELEASE_NOTES_FILE="${RELEASE_NOTES_FILE:-}"
# dl.xiaotu.online 是 OSS 自定义域名（CNAME 直连 OSS，无 CDN 层），无需刷新缓存；
# 保留 PURGE 开关仅备将来接入 CDN（PURGE=true 开启）。
PURGE="${PURGE:-false}"

# ---- 依赖：manifest_v2.py / guard.py 均为纯标准库，python3 即可 ----
command -v python3 >/dev/null 2>&1 || { echo "未找到 python3" >&2; exit 1; }
command -v shasum >/dev/null 2>&1 || { echo "未找到 shasum" >&2; exit 1; }

# ---- 凭据文件路径与解析函数已在脚本开头定义 ----
mask_ak() {
  local key="${1:-}"
  if [ "${#key}" -le 8 ]; then printf '****'; else printf '%s****' "${key:0:8}"; fi
}

load_oss_credentials() {
  if [ -n "${OSS_ACCESS_KEY_ID:-}" ] && [ -n "${OSS_ACCESS_KEY_SECRET:-}" ]; then
    OSS_CRED_SOURCE="环境变量"
  else
    if [ ! -f "$OSS_CRED_FILE" ]; then
      echo "缺少 OSS 凭据：请设置 OSS_ACCESS_KEY_ID / OSS_ACCESS_KEY_SECRET，" >&2
      echo "或写入仓库外的 ${OSS_CRED_FILE}（权限 600）。" >&2
      exit 1
    fi
    local perm
    perm="$(stat -c %a "$OSS_CRED_FILE" 2>/dev/null || stat -f %Lp "$OSS_CRED_FILE" 2>/dev/null || echo unknown)"
    case "$perm" in
      600|400) ;;
      *) echo "凭据文件权限过宽（${perm}）：先 chmod 600 $OSS_CRED_FILE 再重试。" >&2; exit 1 ;;
    esac
    OSS_ACCESS_KEY_ID="$(cred_value "$OSS_CRED_FILE" OSS_ACCESS_KEY_ID)"
    OSS_ACCESS_KEY_SECRET="$(cred_value "$OSS_CRED_FILE" OSS_ACCESS_KEY_SECRET)"
    if [ -z "$OSS_ACCESS_KEY_ID" ] || [ -z "$OSS_ACCESS_KEY_SECRET" ]; then
      echo "凭据文件缺少 OSS_ACCESS_KEY_ID / OSS_ACCESS_KEY_SECRET：$OSS_CRED_FILE" >&2
      exit 1
    fi
    OSS_CRED_SOURCE="$(basename "$OSS_CRED_FILE")"
  fi
  AK_MASK="$(mask_ak "$OSS_ACCESS_KEY_ID")"
}

assert_cred_not_tracked() {
  git -C "$REPO_ROOT" rev-parse --git-dir >/dev/null 2>&1 || return 0
  if git -C "$REPO_ROOT" grep -qF -- "$OSS_ACCESS_KEY_ID" -- . 2>/dev/null; then
    echo "✗ AccessKey 出现在仓库受版本控制的文件里，已拒绝发布。" >&2
    exit 1
  fi
}

if [ "$OSS_SKIP" != "true" ]; then
  OSS_PY="${OSS_PY:-$HOME/.venv-oss/bin/python}"
  if [ ! -x "$OSS_PY" ]; then
    OSS_PY="$REPO_ROOT/tools/package/.venv/bin/python"
  fi
  if ! "$OSS_PY" -c "import oss2" 2>/dev/null; then
    echo "未找到 oss2 Python SDK，正在安装..."
    python3 -m venv "$HOME/.venv-oss"
    "$HOME/.venv-oss/bin/pip" install -q oss2
    OSS_PY="$HOME/.venv-oss/bin/python"
  fi
  load_oss_credentials
  assert_cred_not_tracked
fi

# ---- 路径 ----
SETUP_SIZE=""
SETUP_SHA256=""
if [ -f "$SETUP_PATH" ]; then
  SETUP_SIZE="$(stat -f %z "$SETUP_PATH" 2>/dev/null || stat -c %s "$SETUP_PATH")"
  SETUP_SHA256="$(shasum -a 256 "$SETUP_PATH" | awk '{print $1}')"
fi
PUBLISHED_AT="$(date -u +%Y-%m-%dT%H:%M:%SZ)"

# 灰度白名单：写入已签名 v2 清单的 platforms.windows.rollout_whitelist。
# 文件不存在表示不带白名单；改名单后必须重签并重新上传清单。
ROLLOUT_WHITELIST_FILE="${ROLLOUT_WHITELIST_FILE:-$REPO_ROOT/deploy/rollout_whitelist.txt}"
apply_rollout_whitelist() {
  local target="$1"
  [ -s "$ROLLOUT_WHITELIST_FILE" ] || return 0
  echo "写入灰度白名单：$target ← $ROLLOUT_WHITELIST_FILE"
  python3 "$REPO_ROOT/tools/package/manifest_whitelist.py" \
    --manifest "$target" --key "$SIGNING_KEY" \
    --file "$ROLLOUT_WHITELIST_FILE" --platform windows --out "$target"
}

SETUP_KEY="$PRODUCT_DIR/$V2_SETUP_NAME"
SETUP_PUBLIC_URL="$CDN_DOMAIN/$SETUP_KEY"
[ -n "$ZIP_SHA256" ] && ZIP_KEY="$PRODUCT_DIR/$V2_ZIP_NAME" && ZIP_PUBLIC_URL="$CDN_DOMAIN/$ZIP_KEY"
MANIFEST_KEY="$PRODUCT_DIR/updates/$CHANNEL/manifest.json"
MANIFEST_PUBLIC="$CDN_DOMAIN/$MANIFEST_KEY"

# 发行说明：与 mote / devcard 同一约定——仓库里有 docs/release-notes-<版本>.html
# 就自动上传并写入清单 notes_url；也可用 RELEASE_NOTES_FILE 显式指定其它文件。
NOTES_KEY="$PRODUCT_DIR/release-notes-$VERSION.html"
if [ -z "$RELEASE_NOTES_FILE" ] && [ -z "$RELEASE_NOTES_URL" ] \
   && [ -f "$REPO_ROOT/docs/release-notes-$VERSION.html" ]; then
  RELEASE_NOTES_FILE="$REPO_ROOT/docs/release-notes-$VERSION.html"
fi
if [ -n "$RELEASE_NOTES_FILE" ]; then
  [ -f "$RELEASE_NOTES_FILE" ] || { echo "发行说明不存在：$RELEASE_NOTES_FILE" >&2; exit 1; }
  [ -n "$RELEASE_NOTES_URL" ] || RELEASE_NOTES_URL="$CDN_DOMAIN/$NOTES_KEY"
fi
# notes_url 会被客户端直接打开，必须是绝对 http(s) 地址，相对路径会变成死链。
if [ -n "$RELEASE_NOTES_URL" ]; then
  case "$RELEASE_NOTES_URL" in
    http://*|https://*) ;;
    *) echo "RELEASE_NOTES_URL 必须是绝对 http(s) 地址：$RELEASE_NOTES_URL" >&2; exit 2 ;;
  esac
fi

# ---- 壳专属更新：v2 shell 清单 + relayup 单文件源 ----
# full：清单写 artifacts.setup + artifacts.shell-tree（**不写 shell**）。
#   安装版没有 shell 可选项，回落到 setup 走 Inno 全量：壳与 server 一起换；
#   绿色版仍按 shell-tree 走 relayup archive 整树替换。
#   全量发布必须用 full：安装版若选到 artifacts.shell，relayup file 模式只替换
#   xiaotu-shell.exe，server 会永远停在旧版，服务端业务修复传不到安装版用户。
# file：清单只写 artifacts.shell，安装版 relayup file 模式只换壳；
#   仅用于“只改壳”的紧急热修（server 本次不更新）。
# file+tree：同时发布 artifacts.shell-tree，绿色版走 relayup archive 整树替换；
#   用于没有 setup 的壳专发包。
# inno：清单只写 artifacts.setup；安装版可用，但绿色版无法更新，优先用 full。
# skip：本次不动壳清单（例如只改服务端、不想触发壳重启）。
SHELL_UPDATE_MODE="${SHELL_UPDATE_MODE:-auto}"
SHELL_ARTIFACT_LOCAL=""
SHELL_TREE_ARTIFACT_LOCAL=""
SHELL_MANIFEST_LOCAL=""
SHELL_RELAYUP_MANIFEST_LOCAL=""
SHELL_RELAYUP_SIG_LOCAL=""
SHELL_TREE_MANIFEST_LOCAL=""
SHELL_TREE_SIG_LOCAL=""
SHELL_ARTIFACT_KEY=""
SHELL_TREE_ARTIFACT_KEY=""
SHELL_MANIFEST_KEY="$PRODUCT_DIR/updates/$CHANNEL/shell/manifest.json"
SHELL_RELAYUP_MANIFEST_KEY="$PRODUCT_DIR/updates/$CHANNEL/shell-relayup/manifest.json"
SHELL_RELAYUP_SIG_KEY="$SHELL_RELAYUP_MANIFEST_KEY.sig"
SHELL_TREE_MANIFEST_KEY="$PRODUCT_DIR/updates/$CHANNEL/shell-relayup-tree/manifest.json"
SHELL_TREE_SIG_KEY="$SHELL_TREE_MANIFEST_KEY.sig"

if [ "$NOTES_ONLY" != "true" ]; then
  if [ "$SHELL_UPDATE_MODE" = "auto" ]; then
    if [ -f "$ZIP_PATH" ] && [ -f "$SETUP_PATH" ]; then
      SHELL_UPDATE_MODE="full"
    elif [ -f "$ZIP_PATH" ]; then
      SHELL_UPDATE_MODE="file+tree"
    elif [ -f "$SETUP_PATH" ]; then
      SHELL_UPDATE_MODE="inno"
    else
      SHELL_UPDATE_MODE="skip"
    fi
  fi
  case "$SHELL_UPDATE_MODE" in
    file|file+tree|full)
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
      # relayup 壳 feed：单文件 artifact，relaunch_exe=xiaotu-shell.exe。
      SHELL_RELAYUP_MANIFEST_LOCAL="$DIST_DIR/shell-relayup/manifest.json"
      SHELL_RELAYUP_SIG_LOCAL="$DIST_DIR/shell-relayup/manifest.json.sig"
      python3 "$REPO_ROOT/tools/release/relayup_manifest.py" generate \
        --version "$VERSION" --build "$BUILD" --channel "$CHANNEL" \
        --artifact "$SHELL_ARTIFACT_LOCAL" \
        --artifact-url "$CDN_DOMAIN/$SHELL_ARTIFACT_KEY" \
        --signature-url "manifest.json.sig" \
        --key "$SIGNING_KEY" --pub "$SIGNING_PUB" \
        --out-dir "$DIST_DIR/shell-relayup"
      python3 "$REPO_ROOT/tools/release/relayup_manifest.py" verify \
        --manifest "$SHELL_RELAYUP_MANIFEST_LOCAL" --signature "$SHELL_RELAYUP_SIG_LOCAL" \
        --pub "$SIGNING_PUB" --artifact "$SHELL_ARTIFACT_LOCAL"
      if [ "$SHELL_UPDATE_MODE" = "full" ]; then
        # 全量发布不给安装版 shell 选项：安装版回落到 setup（Inno 全量），
        # 壳与 server 一起更新；单文件壳产物仍上传，留给 feed 与后续热修。
        SHELL_ARTIFACTS=("setup=$SETUP_PATH")
      else
        SHELL_ARTIFACTS=("shell=$SHELL_ARTIFACT_LOCAL")
      fi

      if [ "$SHELL_UPDATE_MODE" = "file+tree" ] || [ "$SHELL_UPDATE_MODE" = "full" ]; then
        # 绿色版整树归档：去掉标准 zip 的顶层目录，根目录即安装根内容。
        SHELL_TREE_ARTIFACT_LOCAL="$DIST_DIR/xiaotu-shell-${VERSION}-win64-tree.zip"
        SHELL_TREE_ARTIFACT_KEY="$PRODUCT_DIR/xiaotu-shell-${VERSION}-win64-tree.zip"
        python3 "$REPO_ROOT/tools/release/make_tree_zip.py" \
          --src "$ZIP_PATH" --out "$SHELL_TREE_ARTIFACT_LOCAL"
        SHELL_TREE_MANIFEST_LOCAL="$DIST_DIR/shell-relayup-tree/manifest.json"
        SHELL_TREE_SIG_LOCAL="$SHELL_TREE_MANIFEST_LOCAL.sig"
        python3 "$REPO_ROOT/tools/release/relayup_manifest.py" generate \
          --version "$VERSION" --build "$BUILD" --channel "$CHANNEL" \
          --artifact "$SHELL_TREE_ARTIFACT_LOCAL" --archive \
          --artifact-url "$CDN_DOMAIN/$SHELL_TREE_ARTIFACT_KEY" \
          --signature-url "manifest.json.sig" \
          --key "$SIGNING_KEY" --pub "$SIGNING_PUB" \
          --out-dir "$DIST_DIR/shell-relayup-tree"
        python3 "$REPO_ROOT/tools/release/relayup_manifest.py" verify \
          --manifest "$SHELL_TREE_MANIFEST_LOCAL" --signature "$SHELL_TREE_SIG_LOCAL" \
          --pub "$SIGNING_PUB" --artifact "$SHELL_TREE_ARTIFACT_LOCAL" --archive
        SHELL_ARTIFACTS+=("shell-tree=$SHELL_TREE_ARTIFACT_LOCAL")
      fi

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
      ;;
    inno)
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
      ;;
    skip)
      echo "[shell] SHELL_UPDATE_MODE=skip：本次不发布壳更新清单"
      ;;
    *)
      echo "SHELL_UPDATE_MODE 必须是 full / file / file+tree / inno / skip：$SHELL_UPDATE_MODE" >&2; exit 1 ;;
  esac
fi

echo "===== OSS 发布 · Windows 安装包 ====="
echo "版本 / channel：          ${VERSION} / ${CHANNEL}"
if [ "$NOTES_ONLY" != "true" ]; then
echo "build：                   ${BUILD}"
echo "安装包：                  ${SETUP_PATH} （${SETUP_SIZE} 字节）"
echo "远端文件名（v2）：        ${V2_SETUP_NAME}"
echo "sha256：                  ${SETUP_SHA256}"
fi
echo "bucket / region：         ${OSS_BUCKET:-<dry-run>} / ${OSS_REGION:-<dry-run>}"
echo "AK / 来源：               ${AK_MASK:-<dry-run>} / ${OSS_CRED_SOURCE:-<dry-run>}"
echo "域名：                    ${CDN_DOMAIN}"
echo "OSS key："
[ "$NOTES_ONLY" != "true" ] && echo "  setup.exe：             ${SETUP_KEY}"
[ "$NOTES_ONLY" != "true" ] && [ -n "$ZIP_KEY" ] && echo "  zip（绿色包）：         ${ZIP_KEY}（${ZIP_SIZE} 字节）"
echo "  manifest.json：         ${MANIFEST_KEY}"
[ -n "$RELEASE_NOTES_FILE" ] && echo "  发行说明：              ${NOTES_KEY}（${RELEASE_NOTES_URL}）"
[ "${OSS_SKIP}" = "true" ] && echo "(dry-run：不上传)"

STAGE="$(mktemp -d -t xiaotu-win-stage)"
trap 'rm -rf "$STAGE"' EXIT
# 清单直接写 dist/；STAGE 只放仅补发说明页时的线上清单快照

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

# ---- 仅补发说明页：上传 notes + resign 重签清单，不碰安装包 / 绿色包 ----
if [ "$NOTES_ONLY" = "true" ]; then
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
fi

MANIFEST_V2_PY="$REPO_ROOT/tools/release/manifest_v2.py"
MANIFEST_LOCAL="$DIST_DIR/manifest.json"

# ---- 灰度与强制更新（与 Mote / DevCard 同一口径，默认全量 + 非强制）----
# 校验在 tools/release/publish_args.py（三仓库共享，由 sync_guard.sh 同步），这里只收集参数
PUBLISH_ARGS_SH="$(python3 "$REPO_ROOT/tools/release/publish_args.py" validate \
  --product xiaotu \
  --rollout "${ROLLOUT_PERCENT:-100}" \
  --mandatory "${MANDATORY:-}" \
  --mandatory-reason "${MANDATORY_REASON:-}" \
  --mandatory-deadline "${MANDATORY_DEADLINE:-}" \
  --emit sh)" || exit 2
eval "$PUBLISH_ARGS_SH"
if [ "$MANDATORY_ON" = "1" ]; then
  echo "更新策略：灰度 ${ROLLOUT_PERCENT}% · 强制更新（${MANDATORY_REASON}${MANDATORY_DEADLINE:+，截止 ${MANDATORY_DEADLINE}}）"
else
  echo "更新策略：灰度 ${ROLLOUT_PERCENT}% · 非强制"
fi

# 另一平台段可能已在线上：先取线上清单，--prev 合并后整体重签，避免覆盖另一平台段
# （dist/manifest.json 是持久文件，每次都先拉线上覆盖，避免拿旧版本当 --prev）
# dry-run 不联网，也不依赖线上清单，避免测试受网络与本机残留产物影响
if [ "$OSS_SKIP" != "true" ]; then
  curl -fsSL "$CDN_DOMAIN/$MANIFEST_KEY" -o "$MANIFEST_LOCAL" 2>/dev/null || rm -f "$MANIFEST_LOCAL"
fi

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

# ---- ③ 发布门禁（三仓库共用 tools/release/guard.py，v2 规则）----
# 校验 v2 命名、版本/构建号单调、同名覆盖风险、manifest.json 签名与产物一致性，
# 以及绿色包内壳的清单地址（v2 要求指向 manifest.json）。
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

# ---- ④ 上传 setup.exe / 绿色包 / manifest.json ----
if [ "$OSS_SKIP" != "true" ]; then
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
  if [ -n "$SHELL_MANIFEST_LOCAL" ]; then
    if [ "$SHELL_UPDATE_MODE" = "file" ] || [ "$SHELL_UPDATE_MODE" = "file+tree" ] || [ "$SHELL_UPDATE_MODE" = "full" ]; then
      echo "===== ④d 上传壳单文件 → $SHELL_ARTIFACT_KEY"
      oss_upload "$SHELL_ARTIFACT_LOCAL" "$SHELL_ARTIFACT_KEY" \
        "public, max-age=31536000, immutable" "application/octet-stream"
      echo "===== ④d 上传壳 relayup 清单 → $SHELL_RELAYUP_MANIFEST_KEY"
      oss_upload "$SHELL_RELAYUP_MANIFEST_LOCAL" "$SHELL_RELAYUP_MANIFEST_KEY" \
        "no-cache, max-age=60" "application/json"
      oss_upload "$SHELL_RELAYUP_SIG_LOCAL" "$SHELL_RELAYUP_SIG_KEY" \
        "no-cache, max-age=60" "text/plain; charset=utf-8"
      if [ -n "$SHELL_TREE_MANIFEST_LOCAL" ]; then
        echo "===== ④d 上传壳整树归档 → $SHELL_TREE_ARTIFACT_KEY"
        oss_upload "$SHELL_TREE_ARTIFACT_LOCAL" "$SHELL_TREE_ARTIFACT_KEY" \
          "public, max-age=31536000, immutable" "application/zip"
        echo "===== ④d 上传壳整树 relayup 清单 → $SHELL_TREE_MANIFEST_KEY"
        oss_upload "$SHELL_TREE_MANIFEST_LOCAL" "$SHELL_TREE_MANIFEST_KEY" \
          "no-cache, max-age=60" "application/json"
        oss_upload "$SHELL_TREE_SIG_LOCAL" "$SHELL_TREE_SIG_KEY" \
          "no-cache, max-age=60" "text/plain; charset=utf-8"
      fi
    fi
    echo "===== ④d 上传壳清单 → $SHELL_MANIFEST_KEY"
    oss_upload "$SHELL_MANIFEST_LOCAL" "$SHELL_MANIFEST_KEY" \
      "no-cache, max-age=60" "application/json"
  fi
  if [ -n "$RELAYUP_MANIFEST_LOCAL" ]; then
    echo "===== ④c 上传 relayup 清单 → $RELAYUP_MANIFEST_KEY"
    oss_upload "$RELAYUP_ARTIFACT_LOCAL" "$RELAYUP_ARTIFACT_KEY" \
      "public, max-age=31536000, immutable" "application/octet-stream"
    oss_upload "$RELAYUP_MANIFEST_LOCAL" "$RELAYUP_MANIFEST_KEY" \
      "no-cache, max-age=60" "application/json"
    oss_upload "$RELAYUP_SIG_LOCAL" "$RELAYUP_SIG_KEY" \
      "no-cache, max-age=60" "text/plain; charset=utf-8"
  fi
  echo ""
  echo "===== ④b 线上门禁"
  python3 "$GUARD_PY" verify-live "${GUARD_ARGS[@]}"
else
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
fi

# ---- ⑤ purge CDN ----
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

# ---- 完成 ----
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
if [ -n "$SHELL_MANIFEST_LOCAL" ]; then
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
fi
echo ""
echo "→ 立即验证："
if [ "$OSS_SKIP" = "true" ]; then
  echo "  python3 tools/release/manifest_v2.py verify --manifest $MANIFEST_LOCAL --pub $SIGNING_PUB --artifact setup=$SETUP_PATH"
  if [ -n "$RELAYUP_MANIFEST_LOCAL" ]; then
    echo "  python3 tools/release/relayup_manifest.py verify --manifest $RELAYUP_MANIFEST_LOCAL --signature $RELAYUP_SIG_LOCAL --pub $SIGNING_PUB --artifact $RELAYUP_ARTIFACT_LOCAL"
  fi
else
  echo "  curl -s $MANIFEST_PUBLIC | python3 -m json.tool | head -15"
  echo "  python3 tools/release/guard.py verify-live ${GUARD_ARGS[*]}"
fi
