#!/usr/bin/env bash
# 生成开源发布包：源码 + 许可证 + 变更日志 + 校验和，且不含任何用户痕迹
#
# 用法: ./scripts/package_release.sh [版本号]
#   产物: dist/rucheng-<版本>-src.tar.gz 与 SHA256SUMS
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VERSION="${1:-$(grep -m1 'constexpr const char\* kVersion' "$ROOT/src/web_server.cpp" | sed 's/.*"\(.*\)".*/\1/')}"
VERSION="${VERSION:-0.5.0}"
NAME="rucheng-$VERSION"
OUT="$ROOT/dist"
STAGE="$OUT/$NAME"

echo "==> 打包 $NAME"
mkdir -p "$OUT"
rm -rf "$STAGE"
mkdir -p "$STAGE"

# ---- 白名单：只带源码与文档 ----
INCLUDE=(
  CMakeLists.txt
  README.md
  README.en.md
  WINDOWS.md
  CHANGELOG.md
  CONTRIBUTING.md
  LICENSE
  NOTICE
  SECURITY.md
  .gitattributes
  .github
  .gitignore
  config.example.json
  include src web skills examples tests scripts
)

for item in "${INCLUDE[@]}"; do
  [[ -e "$ROOT/$item" ]] && cp -a "$ROOT/$item" "$STAGE/"
done

# ---- 清理任何运行时残留 ----
find "$STAGE" \( -name '.agent_*' -o -name 'config.json' -o -name '*.log' \
  -o -name '__pycache__' -o -name 'dist' \) -exec rm -rf {} + 2>/dev/null || true

# ---- 完整性校验 ----
MISSING=0
for must in src/main.cpp include/agent/agent.hpp web/index.html \
            CMakeLists.txt LICENSE NOTICE CHANGELOG.md README.md; do
  if [[ ! -e "$STAGE/$must" ]]; then
    echo "  ✗ 缺少必需文件: $must"
    MISSING=1
  fi
done
[[ $MISSING -eq 0 ]] && echo "  ✓ 必需文件齐全"

# ---- 无痕迹校验 ----
FAIL=0
if grep -rn --binary-files=text -E 'sk-[a-zA-Z0-9]{16,}' "$STAGE" >/dev/null 2>&1; then
  echo "  ✗ 发现疑似 API key"; FAIL=1
else
  echo "  ✓ 未发现 API key"
fi
if grep -rln --binary-files=text '"role": *"assistant"' "$STAGE" 2>/dev/null \
     | grep -vE '/(tests|web|scripts|examples)/' | grep -q .; then
  echo "  ✗ 发现疑似会话记录"; FAIL=1
else
  echo "  ✓ 未发现会话记录"
fi
if find "$STAGE" \( -name '.agent_*' -o -name 'config.json' -o -name '*.log' \) | grep -q .; then
  echo "  ✗ 仍有运行时文件"; FAIL=1
else
  echo "  ✓ 无运行时文件"
fi
[[ $FAIL -ne 0 ]] && { echo "!! 校验未通过，发布包未生成"; exit 1; }

# ---- LICENSE 完整性 ----
if ! grep -q "Apache License" "$STAGE/LICENSE" || ! grep -q "Version 2.0" "$STAGE/LICENSE"; then
  echo "  ✗ LICENSE 内容异常"; exit 1
fi
echo "  ✓ LICENSE 完整（Apache-2.0）"

# ---- 打包 ----
TARBALL="$OUT/$NAME-src.tar.gz"
tar -czf "$TARBALL" -C "$OUT" "$NAME"
( cd "$OUT" && sha256sum "$(basename "$TARBALL")" > SHA256SUMS )

SIZE=$(du -h "$TARBALL" | cut -f1)
FILES=$(tar -tzf "$TARBALL" | wc -l)
echo
echo "==> 发布包: $TARBALL ($SIZE, $FILES 个条目)"
echo "==> 校验和: $(cat "$OUT/SHA256SUMS")"
echo
echo "包内顶层结构："
( cd "$STAGE" && ls -1 )
rm -rf "$STAGE"
