# CHANGELOG

## v0.5.0 — 命令沙箱 · 多个人格 · 图片附件

> 升级提示：沙箱默认开启（`auto`，内核支持才生效）。若历史命令里有需要写到工作目录之外的用法，
> 用 `--sandbox off` 或设置面板切「关闭」即可。

### 安全

- **命令沙箱（Landlock）**：`run_command` 的子进程在 `exec` 前被内核限制，**写入只允许**
  工作目录、`/tmp`、`/var/tmp`、`/dev/shm`、`~/.cache`、`~/.npm`、`~/.cargo`、`~/.rustup`、
  `~/.gradle`、`~/.m2`、`~/go/pkg`、`~/.local/share`（可用 `extra_writable` 追加）；
  越界写由内核返回 `EACCES`。读与执行不限制（构建需要系统头文件与工具链）
- 三档 `off` / `auto`（默认）/ `strict`（内核不支持就拒绝执行，失败关闭）：
  `--sandbox`、`--sandbox-net on|off`、配置 `sandbox`、设置面板开关、`/sandbox` 命令
- `allow_network=false` 时禁止 TCP bind/connect（需 Landlock ABI 4+）；非 Linux 平台探测为不支持并在界面标注
- **权限预设三档**：`readonly` / `standard` / `trusted`，运行期可切（`--permission`、配置、界面内联下拉）

### 人格

- **多套提示词可切换**：`personas` + `persona` 配置；`--persona` / `--list-personas` / `/persona` /
  界面下拉随时切，切换即替换 system 消息、**下一轮立即生效**，不影响已有历史
- 界面可新建 / 改名 / 删除 / 改提示词，改动**写回 `config.json`**（保留其他字段），重启后仍在
- 内置人格（来自 `system_prompt`）与其它人格**完全等价**：可改名、可切换，有第二个后也能删；
  只写 `"persona": "名字"` 就能给它命名
- `--system-prompt X` 只覆盖本次运行，不写盘

### 界面

- **图片附件体验重做**：回形针选文件 / 拖拽进输入框 / Ctrl+V 粘贴截图，输入框上方显示带缩略图的
  附件卡片（文件名、体积、一键删除），发送后缩略图直接进用户气泡；只有图没字也能发；单张上限 8MB
- **输入框状态行重写**：去掉过时的"低权限"说法，实时拼上沙箱状态
  （`只读命令自动放行 · 写/执行/联网需自确认 · 隐藏文件需认证 · 沙箱限写工作目录/临时目录 · 联网允许`），
  沙箱关闭/不可用时橙色提醒，点一下直接打开设置
- **输入框内联控件**：人格、权限预设、思考开关、思考强度都在对话框底部，改完立即生效
- **自动更新**：启动后台静默检查 + `--check-update` / `--self-update` / `/api/update` + 界面提示条
- **`--web` 自动开浏览器**（`--no-open` 关闭）
- 修复英文环境下错误卡片直接抛异常（提示语引用了不存在的字典）

### 内核与工程

- 内联 data URL 图片可直接发送；会话文件与 `/api/history` 里的内联图片替换成占位文字，
  存档不再被 base64 撑爆
- 工作目录统一规范成绝对路径（沙箱清单、审计、界面展示一致）
- 版本号集中到 `include/agent/version.hpp`，改一处即可
- 跨平台收口：`chmod` 收敛进 `platform::makeExecutable`，自更新自身路径改 `GetModuleFileNameA`，
  `check_win32.sh` 零泄漏

### 测试与脚本

- 新增 `sandbox_test`（对照组可写 / 沙箱内越界被拒 / `/tmp` 可写 / 读不受限 / 禁止联网，不支持的内核自动跳过）
- 新增 `settings_test`（版本比较、权限预设、运行期切换、人格增删改查与持久化 35 条）
- `vision_test` 补 data URL 与 `stripInlineImages` 用例；`ctest` 共 13 套
- `preview.sh` 第二参数改为页面 hash，新增 `#attach` / `#sbxoff` / `#persona` 预览模式

## v0.4.0 — 首个开源版本

如承 (Rucheng)：一个 C++20 写的本地 AI 编码 Agent 内核（库 + CLI + 内嵌 Web UI）。

### 核心

- **Agent 循环**：模型 → 工具调用 → 结果回灌 → 最终回答，最多 N 轮（可配）
- **可自定义**：`base_url` / 模型 / 系统提示词 / 搜索源 / 技能目录，CLI、配置文件、代码三种入口
- **17 个服务商预置**：DeepSeek、OpenAI、Gemini、智谱、通义、Kimi、硅基流动、OpenRouter、
  火山方舟、Groq、Mistral、xAI、Ollama、LM Studio、vLLM 等（均可自定义 `base_url`）
- **流式输出**：SSE 增量解析，正文、思维链、**工具调用参数**三路分流；网关忽略 `stream` 时自动回落整包解析
  - 工具参数生成中即可见进度：CLI 原地刷新字节数，Web UI 显示「生成中」虚线卡片 + 进度条
- **测试桩**：`tests/stream_stub.py` 可把一次工具调用拆成多个 SSE 分片，用于验证流式链路
- **重试退避**：网络错误与 429/5xx 指数退避
- **上下文裁剪 + token 用量**：按字符阈值裁剪最老历史，每轮显示用量

### 工具与权限

- 工具：`read_file`（批量/按行分段）、`write_file`（批量）、`edit_file`（定点替换）、
  `list_dir`、`run_command`（批量/顺序）、`web_search`（多关键词）、`update_plan`、
  `use_skill`、MCP 远端工具
- **四级权限**：只读自动放行 / 写执行联网需 AI 自确认 / 隐藏文件写入需用户认证 /
  高危命令永不执行；全量审计日志
- 执行器硬约束：工作目录锁定、超时杀进程组、输出上限、环境变量脱敏（KEY/TOKEN/SECRET 不外泄）
- 同一轮内只读调用并行执行，写操作保持串行

### 智能体能力

- **任务规划**：多步任务维护任务清单，实时更新状态
- **技能系统**：`skills/<name>/SKILL.md`，按需 `use_skill` 加载；内置 6 个技能，
  其中 `skill-creator` 是元技能，可让 Agent 自己创建技能
- **MCP**：stdio + JSON-RPC 客户端，自动发现并注册外部工具
- **多模态**：图片以 base64 data URL 内联（png/jpg/webp/gif）
- **思考模式**：解析 `reasoning_content`，含「带 tools 时必须回传」的协议要求

### Web UI

- C++ 内嵌 HTTP 服务，前端单文件零依赖
- Markdown 渲染（含表格、语法高亮、代码折叠复制）、工具卡片、任务清单、思考过程折叠
- 会话持久化与刷新重放、服务商热切换、运行期设置面板、中/英双语
- 出错时给分类诊断（auth/balance/rate_limit/not_found/upstream/network）+ 一键查看日志

### 工程质量

- 10 套单元测试（权限分类、执行器、批量、服务商、中断、多模态、规划、UTF-8、MCP、技能）
- `scripts/check_win32.sh`：用桩头文件对 Windows 分支做静态语法/类型检查
- 平台差异全部收敛在 `platform.hpp`（POSIX / Win32 双实现）
- 无 root 环境下的依赖获取（`apt-get download` + `dpkg-deb -x`）

### 已修复的重要问题

- **崩溃修复**：会话标题按字节截断导致非法 UTF-8，`json.dump` 抛异常使整个 Web 服务
  SIGABRT（`tests/utf8_test.cpp` 覆盖每一个字节长度）
- **权限绕过修复**：`find -delete`/`-exec` 误判为只读、`git config` 写入误判为只读、
  引号拼接命令名绕过黑名单

### 许可

- 以 **Apache-2.0** 发布
- GNU readline 为 GPL-3.0，**默认关闭**（`-DRUCHENG_USE_READLINE=ON` 可开启，
  开启后你的构建产物受 GPL-3.0 约束），详见 `NOTICE`
