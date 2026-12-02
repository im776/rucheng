#!/usr/bin/env bash
# 无 root 依赖安装：下载 .deb 并解包到 third_party/sysroot
# 说明：本机 sudo 被禁用（no-new-privileges），但 apt-get download 不需要 root。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DEBDIR="$ROOT/third_party/debs"
SYSROOT="$ROOT/third_party/sysroot"
PKGS=(libcurl4-openssl-dev nlohmann-json3-dev)

mkdir -p "$DEBDIR" "$SYSROOT"

echo "==> 下载开发包: ${PKGS[*]}"
(cd "$DEBDIR" && apt-get download "${PKGS[@]}")

echo "==> 解包到 $SYSROOT"
for deb in "$DEBDIR"/*.deb; do
    dpkg-deb -x "$deb" "$SYSROOT"
    echo "    $(basename "$deb")"
done

# libcurl.so 符号链接指向的 soname 本机不存在（只在运行时包 libcurl4 里），
# 因此 CMake 直接链接 /usr/lib/x86_64-linux-gnu/libcurl.so.4。

echo "==> 校验"
test -f "$SYSROOT/usr/include/x86_64-linux-gnu/curl/curl.h" || { echo "缺少 curl.h"; exit 1; }
test -f "$SYSROOT/usr/include/nlohmann/json.hpp" || { echo "缺少 json.hpp"; exit 1; }
echo "依赖就绪。"
