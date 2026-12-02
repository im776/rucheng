#!/usr/bin/env bash
# 单文件编译并运行：不用手敲一长串 -I / -L 参数
#
# 用法:
#   ./scripts/run_one.sh examples/kaljf.cpp            # 编译后立刻运行
#   ./scripts/run_one.sh examples/kaljf.cpp arg1 arg2   # 传运行参数
#   NO_RUN=1 ./scripts/run_one.sh examples/kaljf.cpp    # 只编译不运行
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SYS="$ROOT/third_party/sysroot/usr"
LIB="$ROOT/build/libagent_core.a"

if [[ $# -lt 1 ]]; then
    sed -n '2,8p' "$0" | sed 's/^# \?//'
    exit 2
fi

SRC="$1"; shift
[[ -f "$SRC" ]] || { echo "源文件不存在: $SRC" >&2; exit 2; }

# 库没编过就先编库
if [[ ! -f "$LIB" ]]; then
    echo "==> 首次使用，先构建 agent_core ..."
    cmake -S "$ROOT" -B "$ROOT/build" -DCMAKE_BUILD_TYPE=Release > /dev/null
    cmake --build "$ROOT/build" --target agent_core -j"$(nproc)" > /dev/null
fi

NAME="$(basename "${SRC%.cpp}")"
if [[ "${DEBUG:-0}" == "1" ]]; then
    OUT="$ROOT/build/${NAME}_debug"
    OPT=(-g -O0)
else
    OUT="$ROOT/build/$NAME"
    OPT=(-O2)
fi
echo "==> 编译 $SRC -> $OUT"
g++ -std=c++20 "${OPT[@]}" -Wall -Wextra \
    -I"$ROOT/include" \
    -I"$SYS/include" \
    -I"$SYS/include/x86_64-linux-gnu" \
    -o "$OUT" "$SRC" "$LIB" \
    /usr/lib/x86_64-linux-gnu/libcurl.so.4

if [[ "${NO_RUN:-0}" == "1" ]]; then
    echo "==> 只编译，未运行"
    exit 0
fi

echo "==> 运行"
exec "$OUT" "$@"
