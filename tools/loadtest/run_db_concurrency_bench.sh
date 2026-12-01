#!/usr/bin/env bash
# 用仓库真实引擎跑数据库并发压测。
#
#   tools/loadtest/run_db_concurrency_bench.sh --duration 15 \
#       --phase writers=1,readers=4 --phase writers=8,readers=4
#
# 首次运行前先构建核心静态库（任意常规构建目录均可，默认 build/）：
#   cmake --build build --target xiaotu_core -j
#
# 可用环境变量覆盖：
#   BUILD_DIR  构建目录，默认 <repo>/build
#   CXX        编译器，默认 c++
#   OUT        压测器输出路径，默认 <BUILD_DIR>/db_concurrency_bench
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT/build}"
CORE_LIB="$BUILD_DIR/core/libxiaotu_core.a"
WIN_LIB="$(find "$BUILD_DIR/modules/win_encoding" -name 'libwin_encoding.a' 2>/dev/null | head -1 || true)"
CXX="${CXX:-c++}"
OUT="${OUT:-$BUILD_DIR/db_concurrency_bench}"

if [ ! -f "$CORE_LIB" ]; then
  echo "缺少 $CORE_LIB" >&2
  echo "请先构建核心库：cmake --build $BUILD_DIR --target xiaotu_core -j" >&2
  exit 1
fi
if [ -z "$WIN_LIB" ] || [ ! -f "$WIN_LIB" ]; then
  echo "缺少 win_encoding 静态库（$BUILD_DIR/modules/win_encoding）" >&2
  echo "请先完成一次常规构建。" >&2
  exit 1
fi

"$CXX" -std=c++20 -O2 -I "$ROOT/core/include" \
  "$ROOT/tools/loadtest/db_concurrency_bench.cpp" \
  "$CORE_LIB" "$WIN_LIB" -lpthread -o "$OUT"
exec "$OUT" "$@"
