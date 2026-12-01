#!/usr/bin/env bash
# 分档放量（可复用 · 不依赖 GNU coreutils）
#
# 背景：macOS 自带环境没有 timeout / gtimeout。历史临时脚本用 `timeout` 限时启动
# 内层放量，命令不存在导致每档立即失败、却仍打印「已上传并保持」。本脚本：
#   - 不调用 timeout：后台启动 tools/package/rollout_oss.sh、记录 PID，
#     轮询线上清单直到目标比例生效，再 kill + wait；
#   - 每档都以线上清单回读值为准，回读不等于目标比例即记失败并非零退出；
#   - 参数化（--platform / --steps / --interval），下次发版直接复用。
#
# 为什么保留内层 rollout_oss.sh：它要求 --steps 的最后一档必须是 100（单档 10/50
# 会被拒绝）。中间档以「目标档 + 100」启动，确认目标档生效后立即终止，从而停在
# 中间档；最后一档 100 让它自然跑完（它自带 CDN 轮询）。
#
# 用法：
#   tools/package/rollout_tiers.sh --platform macos --steps 10,50,100 --interval 2h,2h,4h --yes
#   # --interval 是「每档执行前的等待」：10% 前等 2h，50% 前再等 2h，100% 前再等 4h
#   # 只给一个值时所有档共用。
#
# 参数：
#   --product NAME     目前仅支持 xiaotu（默认 xiaotu）
#   --channel NAME     stable / beta（默认 stable）
#   --platform NAME    macos / windows / all（默认 macos）
#   --steps LIST       逗号分隔、严格递增、以 100 结尾，例如 10,50,100
#   --interval LIST    每档执行前的等待（s/m/h/d）；单个值或与 steps 等长的列表
#   --tier-timeout SEC 每档等待线上生效的上限秒数（默认 300）
#   --dry-run          只打印计划，不接触线上
#   --yes              非交互确认（CI / launchd 必须显式给）
#
# 退出码：0 全部档位回读通过；3 回读与目标不一致；4 内层放量失败；2 参数错误。
# 日志：dist/rollout/rollout-tiers-<时间戳>.log（同时输出到终端）。
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT"

PRODUCT="xiaotu"
CHANNEL="stable"
PLATFORM="macos"
STEPS="10,50,100"
INTERVAL=""
TIER_TIMEOUT=300
DRY_RUN="false"
ASSUME_YES="false"

while [ $# -gt 0 ]; do
  case "$1" in
    --product) PRODUCT="${2:?--product 需要值}"; shift 2 ;;
    --channel) CHANNEL="${2:?--channel 需要值}"; shift 2 ;;
    --platform) PLATFORM="${2:?--platform 需要值}"; shift 2 ;;
    --steps) STEPS="${2:?--steps 需要值}"; shift 2 ;;
    --interval) INTERVAL="${2:?--interval 需要值}"; shift 2 ;;
    --tier-timeout) TIER_TIMEOUT="${2:?--tier-timeout 需要值}"; shift 2 ;;
    --dry-run) DRY_RUN="true"; shift ;;
    --yes|-y) ASSUME_YES="true"; shift ;;
    -h|--help) sed -n '2,/^$/p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "未知参数：$1（--help 查看用法）" >&2; exit 2 ;;
  esac
done

case "$PRODUCT" in xiaotu) ;; *) echo "PRODUCT 目前仅支持 xiaotu" >&2; exit 2 ;; esac
case "$CHANNEL" in stable|beta) ;; *) echo "CHANNEL 必须是 stable / beta" >&2; exit 2 ;; esac
case "$PLATFORM" in macos|windows|all) ;; *) echo "PLATFORM 必须是 macos / windows / all" >&2; exit 2 ;; esac

MANIFEST_PUBLIC="https://dl.xiaotu.online/$PRODUCT/updates/$CHANNEL/manifest.json"
LOG_DIR="$ROOT/dist/rollout"
mkdir -p "$LOG_DIR"
LOG="$LOG_DIR/rollout-tiers-$(date +%Y%m%d%H%M%S).log"
exec > >(tee -a "$LOG") 2>&1

log() { echo "[$(date '+%F %T')] $*"; }
die() { log "失败：$*"; exit "${2:-2}"; }

parse_duration() {  # 24h / 90m / 30s / 2d / 纯秒数
  local raw="$1" unit="" num=""
  case "$raw" in *[smhd]) unit="${raw: -1}"; num="${raw%?}" ;; *) num="$raw" ;; esac
  [[ "$num" =~ ^[0-9]+$ ]] || return 1
  case "$unit" in
    d) echo $(( num * 86400 ));; h) echo $(( num * 3600 ));;
    m) echo $(( num * 60 ));; s|"") echo "$num";; *) return 1;;
  esac
}

IFS=',' read -r -a STEP_LIST <<< "$STEPS"
[ "${#STEP_LIST[@]}" -gt 0 ] || die "--steps 不能为空"
prev=0
for step in "${STEP_LIST[@]}"; do
  [[ "$step" =~ ^[0-9]+$ ]] || die "非数字档位：$step"
  [ "$step" -ge 1 ] && [ "$step" -le 100 ] || die "档位必须在 1–100：$step"
  [ "$step" -gt "$prev" ] || die "档位必须严格递增：$STEPS"
  prev="$step"
done
[ "${STEP_LIST[${#STEP_LIST[@]}-1]}" = "100" ] || die "最后一档必须是 100：$STEPS"

# --interval：单个值套用全部档；列表必须与档位数等长
WAIT_SECONDS=()
if [ -z "$INTERVAL" ]; then
  for _ in "${STEP_LIST[@]}"; do WAIT_SECONDS+=(0); done
else
  IFS=',' read -r -a RAW_WAITS <<< "$INTERVAL"
  if [ "${#RAW_WAITS[@]}" -eq 1 ]; then
    one="$(parse_duration "${RAW_WAITS[0]}")" || die "无法解析间隔：${RAW_WAITS[0]}"
    for _ in "${STEP_LIST[@]}"; do WAIT_SECONDS+=("$one"); done
  elif [ "${#RAW_WAITS[@]}" -eq "${#STEP_LIST[@]}" ]; then
    for w in "${RAW_WAITS[@]}"; do
      s="$(parse_duration "$w")" || die "无法解析间隔：$w"
      WAIT_SECONDS+=("$s")
    done
  else
    die "--interval 数量（${#RAW_WAITS[@]}）必须为 1 或与档位数（${#STEP_LIST[@]}）一致"
  fi
fi

# 回读线上清单：打印 "macos=10,windows=100"；当所选平台全部等于 want 时退出 0。
# want 传 -1 表示只看不判定。
live_check() {
  local want="$1"
  curl -fsS --max-time 15 "$MANIFEST_PUBLIC?t=$(date +%s)" 2>/dev/null \
    | python3 -c '
import json, sys
p, want = sys.argv[1], int(sys.argv[2])
plats = json.load(sys.stdin).get("platforms", {})
sel = plats if p == "all" else ({p: plats[p]} if p in plats else {})
if not sel:
    print("<空>"); sys.exit(1)
print(",".join("%s=%s" % (k, v.get("rollout_percent", 100)) for k, v in sorted(sel.items())))
sys.exit(0 if want < 0 or all(int(v.get("rollout_percent", 100)) == want for v in sel.values()) else 1)
' "$PLATFORM" "$want"
}

log "分档开始：product=$PRODUCT channel=$CHANNEL platform=$PLATFORM steps=$STEPS"
log "线上回读起点：$(live_check -1 || echo "<读取失败>")"
[ "$DRY_RUN" = "true" ] && log "(dry-run：只打印计划，不启动放量)"
[ "$DRY_RUN" != "true" ] && [ "$ASSUME_YES" != "true" ] && die "非交互运行需显式 --yes"

index=0
for step in "${STEP_LIST[@]}"; do
  wait_s="${WAIT_SECONDS[$index]}"
  index=$((index + 1))

  if [ "$DRY_RUN" = "true" ]; then
    log "[dry-run] 计划：等待 ${wait_s}s 后放量到 ${step}%（platform=${PLATFORM}）"
    continue
  fi

  if [ "$wait_s" -gt 0 ]; then
    log "[$index/${#STEP_LIST[@]}] 等待 ${wait_s}s 后进入 ${step}%"
    sleep "$wait_s"
  fi

  WORK="$(mktemp -d -t xiaotu-tier)"
  trap 'rm -rf "$WORK"' EXIT
  curl -fsSL --max-time 30 "$MANIFEST_PUBLIC?t=$(date +%s)" -o "$WORK/manifest.json" \
    || die "拉取线上清单失败：$MANIFEST_PUBLIC" 4

  log "[$index/${#STEP_LIST[@]}] 开始放量到 ${step}%"
  tier_ok=0
  inner_rc=0
  if [ "$step" = "100" ]; then
    tools/package/rollout_oss.sh --manifest "$WORK/manifest.json" \
      --product "$PRODUCT" --channel "$CHANNEL" --platform "$PLATFORM" \
      --steps 100 --yes
    inner_rc=$?
    [ "$inner_rc" -eq 0 ] && tier_ok=1
  else
    tools/package/rollout_oss.sh --manifest "$WORK/manifest.json" \
      --product "$PRODUCT" --channel "$CHANNEL" --platform "$PLATFORM" \
      --steps "${step},100" --interval "${TIER_TIMEOUT}s" --yes &
    inner=$!
    ok=0
    deadline=$((SECONDS + TIER_TIMEOUT))
    while [ "$SECONDS" -lt "$deadline" ]; do
      if live_check "$step" >/dev/null 2>&1; then ok=1; break; fi
      kill -0 "$inner" 2>/dev/null || break
      sleep 5
    done
    # 中间档以「线上回读 == 目标档」为准：内层被 SIGTERM 停掉（退出码 143）
    # 是预期行为——不停掉它会按自身计划继续升到 100，故 143 不代表失败。
    kill -TERM "$inner" 2>/dev/null
    wait "$inner" 2>/dev/null
    inner_rc=$?
    tier_ok="$ok"
  fi

  actual="$(live_check -1 || true)"
  if [ "$tier_ok" != "1" ]; then
    log "❌ ${step}% 档失败：内层退出码 ${inner_rc}，线上回读 ${actual:-<读取失败>}"
    exit 4
  fi
  if ! live_check "$step" >/dev/null 2>&1; then
    log "❌ ${step}% 档回读不一致：线上 ${actual:-<读取失败>}，未达到 ${step}%"
    exit 3
  fi
  log "✅ ${step}% 已生效：线上回读 ${actual}"
done

log "分档结束：$(live_check -1 || echo "<读取失败>")"
