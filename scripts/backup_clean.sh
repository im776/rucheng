#!/usr/bin/env bash
# 生成「干净」的项目备份（如承 / Rucheng）：只含源码与文档，不含任何用户痕迹
#   - 排除：API key（config.json）、会话记录、审计/Web 日志、命令历史、构建产物、依赖缓存
#   - 校验：扫描备份内容，确认没有 key 或会话数据泄漏
#
# 用法: ./scripts/backup_clean.sh [输出目录]
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="${1:-$ROOT/dist}"
STAMP="$(date +%Y%m%d-%H%M%S)"
NAME="Rucheng-clean-$STAMP"
STAGE="$OUT_DIR/$NAME"

mkdir -p "$OUT_DIR" 2>/dev/null || { echo "无法创建输出目录: $OUT_DIR"; exit 1; }
echo "==> 源目录: $ROOT"
echo "==> 备份到: $STAGE"

rm -rf "$STAGE"
mkdir -p "$STAGE"

# ---- 需要保留的内容（白名单，避免漏掉新加的目录） ----
INCLUDE=(
  "CMakeLists.txt"
  "README.md"
  "README.en.md"
  "WINDOWS.md"
  ".gitignore"
  "config.example.json"
  "include"
  "src"
  "web"
  "skills"
  "examples"
  "tests"
  "scripts"
  ".vscode"
)

for item in "${INCLUDE[@]}"; do
  if [[ -e "$ROOT/$item" ]]; then
    cp -a "$ROOT/$item" "$STAGE/"
  fi
done

# ---- 清理备份中残留的运行时文件（万一被白名单带进来） ----
find "$STAGE" -name '.agent_*' -delete 2>/dev/null || true
find "$STAGE" -name 'config.json' -not -name 'config.example.json' -delete 2>/dev/null || true
find "$STAGE" -name '*.log' -delete 2>/dev/null || true
find "$STAGE" -name 'session*.json' -delete 2>/dev/null || true
find "$STAGE" -name '__pycache__' -type d -prune -exec rm -rf {} + 2>/dev/null || true

# ---- 备份说明 ----
cat > "$STAGE/BACKUP-INFO.md" <<EOF
# 干净备份说明

- 生成时间：$(date '+%Y-%m-%d %H:%M:%S')
- 来源：$(basename "$ROOT")
- 内容：**仅源码、文档、构建脚本、前端、测试**，不含任何个人使用痕迹

## 已排除

| 排除项 | 原因 |
| --- | --- |
| \`config.json\` | 含 API key（本备份只带 \`config.example.json\` 模板） |
| \`.agent_sessions/\` | 历史会话内容 |
| \`.agent_web.log\` / \`.agent_audit.log\` | 运行日志与命令审计 |
| \`.agent_history\` | 命令行输入历史 |
| \`build/\` | 编译产物、截图、预览页 |
| \`third_party/\` | 本地依赖缓存（.deb / 解包头文件），用 \`scripts/setup_deps.sh\` 重新生成 |

## 恢复步骤

\`\`\`bash
cd <备份目录>
./scripts/setup_deps.sh      # 无 root 拉取依赖头文件（libcurl / nlohmann-json / readline）
./scripts/build.sh           # 编译
cp config.example.json config.json
# 然后编辑 config.json 填 api_key，或 export DEEPSEEK_API_KEY=sk-...
./build/rucheng             # 或 ./build/rucheng --web 8787
\`\`\`
EOF

# ---- 拷贝完整性校验（避免"什么都没拷进去却报通过"） ----
for must in CMakeLists.txt src/main.cpp include/agent/agent.hpp web/index.html README.en.md; do
  if [[ ! -e "$STAGE/$must" ]]; then
    echo "!! 备份缺少必需文件: $must"
    exit 1
  fi
done

# ---- 配置模板 JSON 校验 ----
if ! python3 -c "import json,sys; json.load(open('$STAGE/config.example.json'))" 2>/dev/null; then
  echo "!! config.example.json 不是合法 JSON，备份中止"
  exit 1
fi

# ---- 无痕迹校验 ----
echo "==> 校验备份内容"
FAIL=0
if grep -rn --binary-files=text -E 'sk-[a-f0-9]{20,}' "$STAGE" >/dev/null 2>&1; then
  echo "  ✗ 发现疑似 API key"; FAIL=1
else
  echo "  ✓ 未发现 API key"
fi
if grep -rln --binary-files=text -E '"role": *"(user|assistant)"' "$STAGE" 2>/dev/null | grep -v '/tests/\|/web/\|/scripts/' | grep -q .; then
  echo "  ✗ 发现疑似会话记录"; FAIL=1
else
  echo "  ✓ 未发现会话记录"
fi
LEAK=$(find "$STAGE" \( -name '.agent_*' -o -name 'config.json' -o -name '*.log' \) 2>/dev/null | head -5)
if [[ -n "$LEAK" ]]; then
  echo "  ✗ 仍有运行时文件：$LEAK"; FAIL=1
else
  echo "  ✓ 无运行时文件残留"
fi

# ---- 打包 ----
TARBALL="$OUT_DIR/$NAME.tar.gz"
tar -czf "$TARBALL" -C "$OUT_DIR" "$NAME"
SIZE=$(du -h "$TARBALL" | cut -f1)
echo "==> 已打包: $TARBALL ($SIZE)"
echo "==> 目录结构预览:"
( cd "$STAGE" && find . -maxdepth 2 -not -path './.*' | sort | head -30 )
rm -rf "$STAGE"

if [[ $FAIL -ne 0 ]]; then
  echo "!! 校验未通过，请检查上面的提示"
  exit 1
fi
echo "==> 完成：备份是干净的"
