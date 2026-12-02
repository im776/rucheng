#!/usr/bin/env bash
# 一键构建并（可选）运行
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"

echo
echo "构建完成: $ROOT/build/rucheng"
echo "自检联网: $ROOT/build/smoke_net"
