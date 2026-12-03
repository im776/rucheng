#!/usr/bin/env bash
# 生成带示例内容的预览页并截图（无需后端、无需浏览器交互，方便调样式）
# 用法: ./scripts/preview.sh [输出图片路径] [#attach|#skills|#error|#en|#table|#history|#settings|#sbxoff|#persona]
#   第二个参数是页面 hash，用来截指定状态
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${1:-$ROOT/build/ui.png}"
HASH="${2:-}"
case "$HASH" in ""|\#*) ;; *) HASH="#$HASH" ;; esac
PREVIEW_DIR="$ROOT/build/preview"
mkdir -p "$PREVIEW_DIR"

python3 - "$ROOT" "$PREVIEW_DIR" <<'PY'
import json, pathlib, sys

root, outdir = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
html = (root / 'web' / 'index.html').read_text()

config = {
    "model": "deepseek-flash", "provider": "deepseek",
    "workspace": str(root),
    "system_prompt": "你是「如承」(Rucheng)，一名资深软件工程师，也是用户随叫随到的编程搭档……",
    "tools": ["get_current_time", "read_file", "list_dir", "write_file",
              "edit_file", "run_command", "web_search", "update_plan"],
    "usage": {"prompt": 12840, "completion": 1663},
    "history_size": 9,
    "version": "0.5.0",
    "permission": "standard",
    "persona": "如承",
    "personas": [
        {"name": "如承", "description": "工程搭档", "system_prompt": "你是「如承」(Rucheng)，一名资深软件工程师……"},
        {"name": "小老师", "description": "把概念讲给新手", "system_prompt": "你是小老师，用通俗比喻解释，多举例子。"},
        {"name": "评审员", "description": "只挑毛病不给结论", "system_prompt": "你是严格的代码评审员，只提问题。"}],
    "sandbox": {"mode": "auto", "allow_network": True, "supported": True, "abi": 8,
                "reason": "Landlock ABI v8", "writable": ["/home/wangcheng/音乐/My Agent", "/tmp"]},
    "thinking": "enabled",
    "reasoning_effort": "low",
    "skills": [
        {"name": "skill-creator", "description": "创建一个新的技能包（SKILL.md），把可复用流程沉淀下来"},
        {"name": "commit-message", "description": "根据当前改动生成符合 Conventional Commits 规范的提交信息"},
        {"name": "code-review", "description": "按固定清单审查一段代码或一个 diff，输出分级问题列表"},
        {"name": "release-notes", "description": "把一段时间的提交或改动整理成面向用户的发布说明"},
        {"name": "security-audit", "description": "快速检查项目常见安全问题：密钥、危险调用、路径边界"}],
    "port": 8787,
    "log_path": "./.agent_web.log",
    "providers": [
        {"name": "deepseek", "base_url": "https://api.deepseek.com", "model": "deepseek-flash"},
        {"name": "deepseek-pro", "base_url": "https://api.deepseek.com", "model": "deepseek-v4-pro"},
        {"name": "ollama", "base_url": "http://127.0.0.1:11434/v1", "model": "qwen2.5-coder"}],
    "plan": [
        {"title": "定位 classifyCommand 中的 find 分支", "status": "done"},
        {"title": "新增 findDangerReason 与引号判定", "status": "done"},
        {"title": "补回归用例", "status": "done"},
        {"title": "重跑 policy_test", "status": "in_progress"}],
}

answer = "\n".join([
    "我先看现状再动手。`find` 目前整体被当作只读，但 `-delete` 和 `-exec` 能删文件、能执行任意命令。",
    "",
    "## 修改方案",
    "",
    "在 `classifyCommand` 里为 `find` 增加危险动作判定：",
    "",
    "```cpp",
    "std::string findDangerReason(const std::vector<std::string>& toks, size_t cmdIdx) {",
    '    static const char* kExecFlags[] = {"-exec", "-execdir", "-ok", "-okdir"};',
    "    for (size_t i = cmdIdx + 1; i < toks.size(); ++i) {",
    "        const std::string t = stripQuotes(toks[i]);",
    '        if (t == "-delete") return "可删除文件";',
    "        for (const char* f : kExecFlags) {",
    '            if (t == f) return "可执行任意命令";',
    "        }",
    "    }",
    "    return \"\";",
    "}",
    "```",
    "",
    "**验证结果**：`policy_test` 43 条用例全部通过，零编译警告。",
])

inject = """
<script>
// ---- 预览模式：不连后端，注入示例内容 ----
const DEMO_CONFIG = __CONFIG__;
window.fetch = (url) => {
  if (String(url).indexOf('/api/sessions') >= 0) {
    return Promise.resolve({ ok: true, json: async () => ({ current: 'a1', sessions: [
      { id: 'a1', title: '把 find 的 -delete 漏洞修一下', updated: 1796190000, messages: 9 },
      { id: 'a2', title: '给 Web UI 加设置面板', updated: 1796180000, messages: 14 },
      { id: 'a3', title: '解释一下 Landlock 怎么做沙箱', updated: 1796170000, messages: 6 },
    ] }) });
  }
  if (String(url).indexOf('/api/history') >= 0) {
    return Promise.resolve({ ok: true, json: async () => ({ messages: [], usage: DEMO_CONFIG.usage }) });
  }
  if (String(url).indexOf('/api/logs') >= 0) {
    return Promise.resolve({ ok: true, json: async () => ({
      path: './.agent_web.log', count: 9,
      lines: [
        '[13:49:46] INFO  Web UI 启动 port=8787 model=deepseek-flash',
        '[13:49:50] INFO  → POST /api/chat (48B)',
        '[13:49:54] ERROR 对话失败 kind=auth HTTP 401: {"error":{"message":"Authentication Fails, Your api key: ****1234 is invalid (request_id: 767e5474)"}}',
        '[13:50:00] WARN  端口 8787 已被占用，尝试 8788',
        '[13:50:04] ERROR 对话失败 kind=not_found HTTP 404: {"error":{"message":"Not Found (request_id: fddd)"}}',
      ].join(String.fromCharCode(10)) }) });
  }
  return Promise.resolve({ ok: true, json: async () => DEMO_CONFIG });
};

if (location.hash !== '#en') { setLang('zh'); }
addUserMessage("把 src/shell.cpp 里 find 的 -delete 漏洞修一下，然后跑测试确认", []);
const md = addAgentMessage();
md.innerHTML = renderMarkdown(__ANSWER__);
md.classList.remove("cursor");

const card = addToolCard("run_command", '{"commands": ["cmake --build build -j4", "./build/policy_test"]}');
card.classList.add("open");
card.querySelector(".tag").textContent = "已完成";
card.querySelector("[data-result]").textContent =
  "退出码: 0\\n输出:\\n[ 92%%] Built target policy_test\\n全部通过 ✅（失败数: 0）";

addPlanCard("任务清单（3/4 完成）\\n  ✓ 1. 定位 classifyCommand 中的 find 分支\\n  ✓ 2. 新增 findDangerReason 与引号判定\\n  ✓ 3. 补回归用例\\n  ▶ 4. 重跑 policy_test   ← 进行中");

renderConfig(DEMO_CONFIG);
state.toolCalls = 3;
state.usage = DEMO_CONFIG.usage;
updateUsage();
$('statusPill').textContent = '就绪';
document.getElementById('chat').scrollTop = document.getElementById('chat').scrollHeight;
if (location.hash === '#skillpanel') {
  renderSkills(DEMO_CONFIG.skills);
  showPanel('skills');
}
if (location.hash === '#skills' || location.hash === '#skillmodal') {
  document.body.insertAdjacentHTML('beforeend', '<style>*{transition:none!important;animation:none!important}</style>');
  renderSkills(DEMO_CONFIG.skills);
  $('skillModalTitle').textContent = 'commit-message';
  $('skillModalDesc').textContent = '根据当前改动生成符合 Conventional Commits 规范的提交信息';
  $('skillModalPath').textContent = 'skills/commit-message/SKILL.md';
  $('skillModalBody').innerHTML = renderMarkdown(__SKILLBODY__);
  if (location.hash === '#skillmodal') $('skillModal').classList.add('open');
}
if (location.hash === '#en') {
  document.body.insertAdjacentHTML('beforeend', '<style>*{transition:none!important;animation:none!important}</style>');
  setLang('en');
  document.getElementById('chat').scrollTop = 0;
}
if (location.hash === '#table') {
  document.body.insertAdjacentHTML('beforeend', '<style>*{transition:none!important;animation:none!important}</style>');
  clearThread();
  addUserMessage("对比一下 deepseek-flash 和 deepseek-v4-pro，用表格给我", []);
  const md2 = addAgentMessage({ replay: true });
  md2.innerHTML = renderMarkdown(__TABLE__);
  $('statusPill').textContent = '就绪';
  document.getElementById('chat').scrollTop = document.getElementById('chat').scrollHeight;
}
if (location.hash === '#history') {
  document.body.insertAdjacentHTML('beforeend', '<style>*{transition:none!important;animation:none!important}</style>');
  replayMessages(__HISTORY__);
  loadSessions();
  $('statusPill').textContent = '就绪';
}
if (location.hash === '#error') {
  document.body.insertAdjacentHTML('beforeend', '<style>*{transition:none!important;animation:none!important}</style>');
  showErrorCard({
    kind: 'auth', status: 401,
    hint: 'API Key 无效或没有权限：检查设置里的 API Key / 服务商是否正确',
    detail: 'HTTP 401: {"error":{"message":"Authentication Fails, Your api key: ****1234 is invalid (request_id: 767e5474-a165)"}}',
    retry: () => {},
  });
  openLogs();
}
if (location.hash === '#attach') {
  document.body.insertAdjacentHTML('beforeend', '<style>*{transition:none!important;animation:none!important}</style>');
  const swatch = (c1, c2, label) => 'data:image/svg+xml;utf8,' + encodeURIComponent(
    '<svg xmlns="http://www.w3.org/2000/svg" width="120" height="120">' +
    '<defs><linearGradient id="g" x1="0" y1="0" x2="1" y2="1">' +
    '<stop offset="0" stop-color="' + c1 + '"/><stop offset="1" stop-color="' + c2 + '"/></linearGradient></defs>' +
    '<rect width="120" height="120" fill="url(#g)"/>' +
    '<text x="60" y="66" font-size="15" fill="#fff" text-anchor="middle" font-family="sans-serif">' + label + '</text></svg>');
  clearThread();
  state.images = [
    { url: swatch('#2f6fed', '#7aa6ff', 'UI 截图'), name: 'settings-panel.png', size: 284 * 1024 },
    { url: swatch('#12a150', '#63d99a', '报错'), name: 'Screenshot 2025-11-20 at 13.48.02.png', size: 1024 * 1024 },
  ];
  renderAttachments();
  addUserMessage("按这两张截图把设置面板和报错卡片的间距调一下", state.images.map(i => i.url));
  const mdA = addAgentMessage();
  mdA.innerHTML = renderMarkdown("收到，两张图我都看了：设置面板行距偏紧，报错卡片的诊断按钮太靠边。我按 8px 栅格重排一下。");
  mdA.classList.remove("cursor");
  $('statusPill').textContent = '就绪';
  document.getElementById('chat').scrollTop = document.getElementById('chat').scrollHeight;
}
if (location.hash === '#persona') {
  DEMO_CONFIG.persona = '小老师';
  DEMO_CONFIG.system_prompt = '你是小老师，用通俗比喻解释，多举例子。';
  renderConfig(DEMO_CONFIG);
  $('statusPill').textContent = '就绪';
}
if (location.hash === '#sbxoff') {
  DEMO_CONFIG.sandbox = { mode: 'off', allow_network: true, supported: true, abi: 8, reason: 'Landlock ABI v8', writable: [] };
  renderConfig(DEMO_CONFIG);
  $('statusPill').textContent = '就绪';
}
if (location.hash === '#settings') {
  // 截图时禁用过渡动画，否则 headless 的虚拟时间会停在动画中途
  document.body.insertAdjacentHTML('beforeend', '<style>*{transition:none!important;animation:none!important}</style>');
  showPanel('settings');
}
</script>
</body>"""
inject = inject.replace("__CONFIG__", json.dumps(config, ensure_ascii=False))
inject = inject.replace("__ANSWER__", json.dumps(answer, ensure_ascii=False))

history = [
    {"role": "user", "content": "把 src/shell.cpp 里 find 的 -delete 漏洞修一下，然后跑测试确认"},
    {"role": "assistant",
     "reasoning_content": "用户要求修复 find 的 -delete 漏洞。find 在只读白名单里，但 -delete/-exec 能删文件、能执行任意命令，"
                          "所以新增 findDangerReason()，命中危险动作就提级到 medium，并补回归用例。",
     "content": "",
     "tool_calls": [{"function": {"name": "run_command",
                                   "arguments": "{\"commands\": [\"cmake --build build -j4\", \"./build/policy_test\"]}"}}]},
    {"role": "tool", "content": "退出码: 0 · [100%] Built target policy_test · 全部通过（失败数: 0）"},
    {"role": "assistant",
     "content": "## 修复完成\n\n`find` 现在会检查 `-delete` / `-exec` / `-execdir` / `-ok`，命中即提级到 medium。\n\n"
                "```cpp\nif (t == \"-delete\") return \"可删除文件\";\n```\n\n**验证结果**：`policy_test` 43 条全通过。"},
]
inject = inject.replace("__HISTORY__", json.dumps(history, ensure_ascii=False))

skill_body = "\n".join([
    "# 生成提交信息",
    "",
    "## 步骤",
    "",
    "1. 用 `run_command` 看改动范围（只读，自动放行）",
    "2. 判断改动类型映射前缀",
    "",
    "| 改动 | 前缀 |",
    "| --- | --- |",
    "| 新功能 | `feat` |",
    "| 修 bug | `fix` |",
    "| 重构 | `refactor` |",
    "",
    "3. 输出格式（首行 ≤ 72 字符）",
    "",
    "```",
    "<type>(<scope>): <简短描述>",
    "",
    "- 要点一",
    "```",
])
inject = inject.replace("__SKILLBODY__", json.dumps(skill_body, ensure_ascii=False))

table_demo = "\n".join([
    "两个模型的对比如下：",
    "",
    "## 能力与价格",
    "",
    "| 模型 | 上下文 | 最大输出 | 工具调用 | 视觉 | 输入价格（每百万 token） |",
    "| --- | ---: | ---: | :---: | :---: | ---: |",
    "| `deepseek-flash` | 1M | 384K | ✓ | ✓ | $0.15（off-peak）/ $0.30 |",
    "| `deepseek-v4-pro` | 1M | 384K | ✓ | — | $0.66 / $1.32 |",
    "| 本地 `qwen2.5-coder` | 32K | 8K | ✓ | — | 免费（自建） |",
    "",
    "**选型建议**：日常改代码用 flash 足够；遇到复杂重构或长链路推理再切 pro。",
    "",
    "| 场景 | 推荐 | 理由 |",
    "| --- | --- | --- |",
    "| 读代码 / 定位 bug | flash | 便宜、够快 |",
    "| 架构设计 / 多文件重构 | v4-pro | 推理更稳 |",
    "| 私密代码 | 本地 vLLM | 不出网 |",
])
inject = inject.replace("__TABLE__", json.dumps(table_demo, ensure_ascii=False))

(outdir / 'index.html').write_text(html.replace('</body>', inject))
print('预览页:', outdir / 'index.html')
PY

CHROME="$(command -v google-chrome || command -v chromium || true)"
if [[ -z "$CHROME" ]]; then
    echo "未找到 chrome，仅生成预览页：$PREVIEW_DIR/index.html"
    exit 0
fi

mkdir -p "$ROOT/build/chrome-profile"
"$CHROME" --headless=new --disable-gpu --no-sandbox \
    --user-data-dir="$ROOT/build/chrome-profile" --hide-scrollbars \
    --window-size=1440,940 --virtual-time-budget=3000 \
    --screenshot="$OUT" "file://$PREVIEW_DIR/index.html${HASH}" 2>/dev/null | tail -1
echo "截图: $OUT"
