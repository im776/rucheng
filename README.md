# 如承 (Rucheng · C++)

**中文** · [English](README.en.md) · [官网](https://im776.github.io/rucheng/)

[![Release](https://img.shields.io/github/v/release/im776/rucheng)](https://github.com/im776/rucheng/releases/latest)
[![CI](https://github.com/im776/rucheng/actions/workflows/ci.yml/badge.svg)](https://github.com/im776/rucheng/actions/workflows/ci.yml)
[![License](https://img.shields.io/badge/license-Apache--2.0-blue.svg)](LICENSE)
[![C++](https://img.shields.io/badge/C%2B%2B-20-00599C.svg)]()
[![Dependencies](https://img.shields.io/badge/deps-libcurl%20%2B%20nlohmann--json-green.svg)]()

一个 C++20 写的 Agent 内核：`agent_core` 静态库 + CLI。**URL、模型、提示词、搜索源全部可自定义**，既能当命令行用，也能当库嵌进别的 C++ 程序。

内置人格「**如承**」(Rucheng)——一名资深软件工程师式的编程搭档，默认以"写代码、读代码、排查 bug、跑验证"的方式工作。
想换人设可以改 `system_prompt`，也可以配**多套人格随时切换**（见「人格」一节），还能给命令执行套上 **Landlock 沙箱**（见「命令沙箱」一节）。

## 环境现状（已配置完成）

| 项目 | 状态 |
| --- | --- |
| 编译器 | g++ 13.3.0（C++20/23） |
| 构建 | CMake 3.28.3 + GNU Make |
| HTTP/TLS | libcurl 8.5.0（头文件在 `third_party/sysroot`，运行库用系统 `libcurl.so.4`） |
| JSON | nlohmann/json 3.11.3 |
| 网络 | `api.deepseek.com`、`cn.bing.com`、`api.tavily.com` 可达；`api.openai.com` 被墙 |
| 权限 | **无 root**（sudo 被 no-new-privileges 禁用）→ 依赖用 `apt-get download` + `dpkg-deb -x` 解包 |

## 快速开始

```bash
export DEEPSEEK_API_KEY="sk-..."   # 换成你自己的 key
./scripts/build.sh

./build/rucheng                              # 交互对话
./build/rucheng --prompt "现在几点？"         # 单次问答
./build/rucheng --model deepseek-v4-pro \
                 --system-prompt "你是一名诗人" \
                 --base-url https://your-gateway.example.com  # 全部可换
./build/search_probe "关键词" bing             # 单独测搜索源
```

## 默认模型：`deepseek-flash`

按 [DeepSeek 官方文档](https://api-docs.deepseek.com/quick_start/pricing)，当前正式模型名是 **`deepseek-flash`**（对应 DeepSeek-V4.1-Flash-1017）和 `deepseek-v4-pro`；旧名 `deepseek-v4-flash`、`deepseek-v4-flash-vision-exp` 已被官方标为退役（仍接受，但实际由 Flash 承接）。所以本项目默认值设为 `deepseek-flash`。

## 四个可自定义项

| 可自定义 | 命令行 | 配置文件 | 代码里 |
| --- | --- | --- | --- |
| 接口 URL | `--base-url` `--path` `--provider` | `providers` / `base_url` / `path` | `opts.llm.base_url` |
| 模型 | `--model` | `model` | `opts.llm.model` |
| 提示词 | `--system-prompt` / `--system-prompt-file` | `system_prompt` / `prompt` | `opts.system_prompt` |
| 搜索 | `--search` `--search-key` `--search-url` `--max-results` `--no-search` | `search.{provider,api_key,endpoint,max_results}` | `opts.search` |
| 人格 | `--persona` `--list-personas` | `personas` / `persona` | `opts.personas` |

采样参数：`--temperature`、`--max-tokens`；任意后端特有字段用 `extra_body` 透传。

## 人格（多套提示词，可切换）

一个人格 = 一套命名的系统提示词 + 一句说明。可以随时加、改、删、切，切换后**下一轮对话立即按新人格说话**
（system 消息会同步替换，不用重开会话）。

```json
{
  "persona": "如承",
  "personas": [
    {"name": "如承", "description": "工程搭档", "system_prompt": "你是「如承」……"},
    {"name": "小老师", "description": "把概念讲给新手", "system_prompt": "用通俗比喻解释，多举例子。"},
    {"name": "评审员", "description": "只挑毛病不给结论", "system_prompt": "你是严格的代码评审员……"}
  ]
}
```

| 入口 | 用法 |
| --- | --- |
| 命令行 | `--persona 小老师` 启动即用；`--list-personas` 列出全部 |
| 交互模式 | `/persona` 看列表，`/persona 小老师` 切换 |
| 网页 | 输入框底部最左侧的人格下拉随时切；设置 →「人格」里可新建 / 改名 / 删除 / 改提示词 |
| 配置文件 | 顶层 `personas` + `persona`（当前生效） |

细节：

- **内置人格也是人格**：没写 `personas` 时，`system_prompt` 会被当作一个人格（默认叫「如承」，
  只写 `"persona": "老王"` 就用这个名字），它和别的人格**完全等价**——可改名、可改提示词、可切换、
  有第二个人格后也能删；保存任何人格改动时会一并写进 `config.json`
- 界面里的增删改会**写回 `config.json`**（保留文件里其他字段），重启后人格还在；写盘失败会提示但仍立即生效
- `--system-prompt X` 视作「临时改掉当前人格的提示词」，只在本次运行有效、不写盘
- 会话切换人格不影响已有历史，只换 system 消息

## 服务商（API）随你换

`config.json` 里用 `providers` 定义任意多个 OpenAI 兼容服务，随时切：

```json
{
  "provider": "deepseek",
  "providers": {
    "deepseek":     { "base_url": "https://api.deepseek.com", "model": "deepseek-flash",
                      "api_key": "$DEEPSEEK_API_KEY" },
    "deepseek-pro": { "base_url": "https://api.deepseek.com", "model": "deepseek-v4-pro",
                      "api_key": "$DEEPSEEK_API_KEY" },
    "ollama":       { "base_url": "http://127.0.0.1:11434/v1", "model": "qwen2.5-coder",
                      "api_key": "ollama" },
    "vllm":         { "base_url": "http://127.0.0.1:8000/v1", "model": "your-model",
                      "api_key": "none" },
    "gateway":      { "base_url": "https://gw.example.com/v1", "model": "deepseek-flash",
                      "api_key": "$GATEWAY_API_KEY",
                      "headers": { "X-Org-Id": "$GATEWAY_ORG" } }
  }
}
```

每个档案可单独指定 `base_url` / `model` / `api_key` / `path` / `headers` / `temperature` / `max_tokens` / `extra_body`。

```bash
./build/rucheng --list-providers          # 列出所有服务商，* 标记当前生效
./build/rucheng --provider ollama         # 启动时换服务商
./build/rucheng --test-api                # 探测当前接口是否可用（GET /models）
```

交互里也能**热切换，不用重启**（上下文保留）：

| 命令 | 作用 |
| --- | --- |
| `/providers` | 列出服务商及当前生效项 |
| `/provider ollama` | 立刻切到该服务商 |
| `/api` | 显示当前地址 / 模型 |

### 两点设计细节

- **密钥不必写进文件**：`api_key`、`base_url`、`headers` 的值都支持 `$VAR` / `${VAR}` 环境变量占位，展开为空时保留原字面量
- **自定义请求头**：`headers` 里的值同样支持环境变量，方便接需要 `X-Api-Key` / `X-Org-Id` 之类的中转网关
- 顶层 `base_url` / `model` / `api_key` 仍然兼容，会覆盖当前档案（省事的临时改法）

## 搜索源（4 种，可插拔）

| provider | 需要 key | 说明 |
| --- | --- | --- |
| `bing`（默认） | 否 | 抓 `cn.bing.com` 结果页，本机实测可用，免注册 |
| `tavily` | 是 | `--search tavily --search-key tvly-xxx`，官方 API |
| `searx` | 否 | 自建/可用 SearXNG 实例：`--search-url https://your-searx`（需开 `format=json`） |
| `custom` | 可选 | 任意返回 JSON 的搜索端点，URL 模板可用 `{query}` 占位 |
| `none` | - | 关闭搜索工具 |

`custom` 的 JSON 兼容三种容器（`results` / `items` / `data`）和常见字段名（`title|name`、`url|link`、`snippet|content|description`），示例：

```bash
./build/rucheng --search custom \
  --search-url 'https://api.example.com/search?q={query}&limit=5' \
  --search-key "$MY_KEY"
```

## 权限预设与安全策略（三档）

安全策略从"一堆开关"收敛成**三个预设**，CLI、配置文件、界面都能切，运行期立即生效：

| 预设 | 工具 | 高权限命令 | 适用场景 |
| --- | --- | --- | --- |
| `readonly` | 只读（读文件/列目录/搜索/看图/技能/规划） | **禁用**写文件与命令执行 | 审阅代码、只想让它看不想让它动 |
| `standard`（默认） | 全部 | 写/执行/联网需 **AI 自己确认**；写隐藏文件需 **用户认证** | 日常开发 |
| `trusted` | 全部 | **免认证**直接放行 | 隔离环境/一次性容器，**不建议日常用** |

```bash
./build/rucheng --permission readonly     # 只读
./build/rucheng --permission trusted      # 危险：等同 --allow-high
```

界面里在**输入框内部底部**就能切（`权限 ▾ 思考开 ▾ low ▾`），不用进设置面板；切到非标准时会显示橙色/红色徽章提醒。
输入框下方还有一行实时状态，比如「只读命令自动放行 · 写/执行/联网需自确认 · 隐藏文件需认证 · 沙箱限写工作目录/临时目录 · 联网允许」，
沙箱关掉或不支持时会变成橙色提醒——点这一行直接打开设置。

无论哪个预设，这些都**始终**生效：高危命令黑名单（`sudo`/`mkfs`/`rm -rf /`…）、工作目录边界、命令超时与输出上限、子进程环境变量脱敏、审计日志。

## 命令沙箱（Landlock，默认开）

权限预设管的是"**要不要跑这条命令**"，沙箱管的是"**跑起来的进程能碰到什么**"。两道防线互相独立。

`run_command` 启动的子进程（以及它的所有后代）在 `exec` 之前会被 [Landlock](https://docs.kernel.org/userspace-api/landlock.html)
限制，**内核级强制、进程自己解不开**：

| 能力 | 沙箱内 |
| --- | --- |
| 读文件 / 执行程序 | 不限制（构建、工具链照常） |
| 写入 / 删除 / 新建 | **只允许**工作目录、`/tmp`、`/var/tmp`、`/dev/shm`、`~/.cache`、`~/.npm`、`~/.cargo`、`~/.rustup`、`~/.gradle`、`~/.m2`、`~/go/pkg`、`~/.local/share` |
| 写 `~/.ssh`、`~/.bashrc`、其他项目、`/etc` | **内核直接拒绝（EACCES）** |
| TCP 连接/监听 | 默认允许；关掉后需要 Landlock ABI 4+ |

```bash
./build/rucheng --sandbox auto            # 默认：内核支持就启用，不支持照常跑
./build/rucheng --sandbox strict          # 内核不支持就拒绝执行命令（失败关闭）
./build/rucheng --sandbox off             # 关闭（命令与主进程同权限）
./build/rucheng --sandbox-net off         # 沙箱内禁止联网（需要 ABI 4+）
```

配置文件和界面同样能设：

```json
{
  "sandbox": {
    "mode": "auto",
    "allow_network": true,
    "extra_writable": ["/data/build-cache"]
  }
}
```

`"sandbox": "off"` / `"sandbox": true` 这种简写也认。界面在**设置 → 命令沙箱**（含"允许联网"开关），
右侧详情面板的「环境」里直接显示 `Landlock ABI v8` 之类的当前状态。交互模式里还有 `/sandbox` 命令。

**边界说明（别误解）**：读取目前不限制——构建要读系统头文件、`$HOME` 下的工具链配置，硬限读会把正常开发打断；
所以它是"防手滑/防越权写"，不是"防读密钥"。真要防读，需要再加读白名单，属于下一步。
非 Linux 平台（macOS / Windows）目前探测结果为不支持：`auto` 下照常执行并在界面标注，`strict` 下拒绝执行。

实测（本机 Linux 7.0，Landlock ABI v8）：沙箱外写工作目录成功；开启后同一命令被拒 `Permission denied`；
工作目录内写入、`2>/dev/null`、`cat` 系统文件、`cmake --build` 均正常。

## 自动更新

```bash
./build/rucheng --check-update     # 查询 GitHub Releases 并比较版本
./build/rucheng --self-update      # 下载当前平台二进制并替换（保留 .bak）
./build/rucheng --no-update-check  # 关掉启动时的后台检查
```

- 启动时**后台静默检查**（不阻塞），有新版本才在 stderr 提示一行
- Web 界面右下角会出现「有新版本可用 · 查看发布页」提示条（`GET /api/update`）
- 自动替换只在你显式 `--self-update` 时发生，不会偷偷换掉正在跑的二进制

## 启动 Web UI 自动开浏览器

```bash
./build/rucheng --web          # 绑定端口后自动用系统浏览器打开
./build/rucheng --web --no-open  # 只启动服务，不开浏览器（服务器/无头环境用这个）
```

## 命令执行与授权分级（run_command / write_file）

给它一个命令行，但按风险分级授权。**默认低权限，高权限必须过认证**：

| 级别 | 范围 | 授权方式 | 例子 |
| --- | --- | --- | --- |
| `low` | 只读 | 自动执行 | `ls`、`cat`、`grep`、`git status`、`cat .env`（读隐藏文件不拦） |
| `medium` | 写普通文件 / 执行命令 / 联网 | **AI 自己确认**：必须传 `purpose` + `confirm=true`，否则工具拒绝并回传纠正指令让模型重调 | `touch notes.md`、`make`、`g++ -o x a.cpp`、`curl`、`git commit` |
| `high` | 写入隐藏文件/目录 | **用户认证**：交互式 y/N 或口令，非交互模式默认拒绝 | `echo X=1 > .env`、`touch .git/config`、`rm .bashrc` |
| `blocked` | 高危破坏 | 永不执行 | `sudo`、`mkfs`、`rm -rf /`、`dd of=/dev/sda`、`curl … \| sh`、写 `/etc/passwd`、`mount`、`shutdown` |

判定是**保守启发式**：按 `|`、`&&`、`;` 切段，逐段识别命令与重定向目标；不认识的命令一律按 `medium` 处理。

```bash
./build/rucheng                          # 交互模式：高权限会弹认证
./build/rucheng --prompt "创建 demo.txt"  # 非交互：medium 可执行，high 一律拒绝
./build/rucheng --auth-token mypw123     # 高权限改口令认证
./build/rucheng --allow-high             # 跳过认证（危险，仅限可信环境）
./build/rucheng --shell off              # 关闭命令执行
./build/rucheng --shell-timeout 10       # 命令超时秒数
./build/rucheng --no-write               # 关闭 write_file
```

交互模式下的认证提示：

```
┌─ 需要用户认证 ─────────────────────────────
│ 级别: high
│ 操作: write_file: .env.local
│ 原因: 写入隐藏文件，需要用户认证
│ 允许执行? 输入 y 确认，其他任意输入拒绝: y
└─ ✓ 已授权
已写入 .env.local（17 字节，high 级）
```

### 命令执行的硬性约束

- 工作目录锁定在 `workspace_root`，子进程 `chdir` 进去，文件类工具用 `weakly_canonical` 拒绝 `..` 越界
- 单条命令超时（默认 30s）后 `SIGKILL` 整个进程组
- 输出上限 100KB，超出截断并终止进程
- `rlimit`：CPU、`FSIZE` 64MB、`NOFILE` 512、禁用 core dump
- **环境变量脱敏**：子进程拿不到含 `KEY`/`TOKEN`/`SECRET`/`PASSWORD`/`CREDENTIAL` 的变量（API key 不会漏给命令）
- 审计日志 `.agent_audit.log` 记录每一次 `executed` / `denied` / `blocked` / `needs_self_confirm`，含时间、级别、原因、退出码；交互里 `/audit` 可看

## 批量与并行（减少往返）

如承会自己把同类操作合并成一次调用；每个工具都同时支持"单个"和"批量"参数：

| 工具 | 单个参数 | 批量参数 | 语义 |
| --- | --- | --- | --- |
| `read_file` | `path` | `paths: []`（≤50） | 一次读多个文件；大文件用 `offset`/`limit` 按行分段 |
| `edit_file` | — | — | 定点替换 `old_string` → `new_string`，改代码优先用它 |
| `list_dir` | `path` | `paths: []` | 一次列多个目录 |
| `write_file` | `path` + `content` | `files: [{path, content}]`（≤30） | 一次写多个文件 |
| `run_command` | `command` | `commands: []`（≤20） | 按顺序执行多条命令，逐条给退出码 |
| `web_search` | `query` | `queries: []`（≤5） | 多关键词搜索，结果分段合并 |
| `update_plan` | — | `steps: []` | 整表替换任务清单，跟踪多步任务进度 |

同一轮里模型发出多个互不依赖的**只读**调用（`read_file`/`list_dir`/`get_current_time`/`web_search`/`low` 级命令）时，框架用多线程**并行执行**；含写/执行/联网的批次保持**串行**，避免相互干扰。实测 3 个搜索并行 0.27 秒，而单次就要 0.23 秒。

### 批量下的授权语义

- 一批命令里只要有一条命中 `blocked`，**整批都不执行**并列出是哪条
- 批量写文件时，若混入隐藏文件：**只弹一次认证**，通过则全部写入；未通过则只跳过隐藏文件，普通文件照常写入
- 缺 `purpose` / `confirm` 时整批拒绝，并回传纠正指令让模型重调

## 近期增强（可靠性 / 体验 / 多模态）

### 流式输出与重试

- 默认开启 SSE 流式：模型逐字返回、边收边打印；`--no-stream` 可关
- **工具调用也流式**：模型还在生成工具参数时就能看到进度
  - CLI：`[工具生成中] #1 write_file … 616 字节`（原地刷新，限流 120ms）
  - Web UI：虚线「生成中…」卡片 → 实时字节数 + 流动进度条，参数生成完自动变成正式工具卡片
  - 长参数场景（写几百行文件）不再出现"界面卡住"的错觉
- 网络错误与 429/5xx 自动重试（指数退避）：`max_retries`（默认 3）、`retry_base_ms`（默认 800）
- 若网关忽略 `stream=true` 直接返回整包 JSON，客户端会自动回落解析

### 上下文与用量

- 超过 `context_max_chars`（默认 180000 字符）时自动裁掉最老的历史，保留 `context_keep_recent`（默认 12）条；裁剪不会留下孤立的 tool 消息
- 每轮显示 token 用量：`· tokens ↑1821 ↓349 · 已裁剪 2 条历史`
- `/usage` 查看累计用量

### 交互体验

- 终端里启用 GNU readline：↑↓ 翻历史、Ctrl+A/E 行首行尾、历史持久化到 `.agent_history`
- 管道/脚本输入自动退化为普通 `getline`（便于测试）
- `/save [文件]`、`/load [文件]` 存取会话（默认 `session.json`，含 system 提示词与全部消息）
- **Ctrl+C** 会中止正在进行的请求并杀掉正在运行的子进程，Agent 本身优雅退出
- 启动时校验配置：`timeout_sec<=0`、`max_tool_rounds<0`、`temperature>2`、`max_results=999` 之类会被自动纠正并打印警告

### 多模态（看图）

```bash
./build/rucheng --prompt "这张图里是什么？" --image screenshot.png
./build/rucheng --prompt "对比这两张" --image a.png --image b.png
```

图片以 base64 data URL 内联发送（png/jpg/webp/gif），单张上限 8MB；`deepseek-flash` 支持视觉输入。

Web UI 里加图不用输路径：点输入框左下角**回形针**选文件、直接把图片**拖进输入框**，或者截图后 **Ctrl+V 粘贴**，
都会在输入框上方生成**缩略图卡片**（文件名 + 体积 + 一键删除），发送后缩略图直接出现在你的气泡里。
图片只附加到当轮消息；会话文件与 `/api/history` 里内联图片会被替换成占位文字，不会被 base64 撑爆。

### 权限判定的已知漏洞已修复

`find -delete/-exec`、`git config --global`、引号拼接命令名（`r''m`）三类绕过已修复并补了回归用例；`--allow-high` 之外仍建议不要在生产目录跑 `run_command`。

## 任务规划（update_plan）

多步任务不再是"想到哪做到哪"：如承会自己维护一份任务清单，边做边更新进度。

```
你> 新建一个测试程序，编译运行确认，最后删掉

Agent> 任务清单（1/4 完成）
  ✓ 1. 查看项目结构与现有代码风格
  ▶ 2. 新建 examples/xxx.cpp   ← 进行中
  ○ 3. 编译并运行确认输出
  ○ 4. 清理临时文件
```

- 计划变更后 CLI 会自动打印最新清单，`/plan` 随时查看，`/plan clear` 清空
- 工具是**整表替换**语义：每次传完整步骤列表 + 状态（`pending` / `in_progress` / `done` / `failed`），框架据此算进度
- 只对需要 3 步以上、跨多次工具调用的任务建计划；简单问题不建（提示词里已约束，避免为了规划而规划）
- 计划随会话一起 `/save` `/load`，并会写进导出文件
- 同一时刻多个 `in_progress` 会给出提示，全部完成时会明确告知

## Web 界面（内嵌，零依赖）

C++ 二进制自己起 HTTP 服务，前端是单文件 `web/index.html`（无构建步骤、无 CDN 依赖）：

```bash
./build/rucheng --web            # 默认 http://127.0.0.1:8787/
./build/rucheng --web 9000       # 换端口
```

界面参照常见 AI 工作台的三栏结构：

- **左栏**：新对话 / 会话 / 设置 / 回到最新
- **中间**：对话流。Markdown 渲染（标题、列表、**表格**、引用、链接）、代码块带**语法高亮 + 一键复制 + 超长折叠**（超过 18 行显示"已隐藏 N 行"）、工具调用折叠卡片（展开看参数与结果）、任务清单卡片、流式逐字输出带光标
- **左栏**：技能面板（技能卡片 + 预览 + 新建），设置抽屉也从这一列滑出
- **右栏**：环境（工作目录、模型、服务商、流式开关）/ 工具清单 / MCP / 任务清单实时进度 / 上下文用量条 / 当前提示词 / 本轮工具调用次数
- **底部**：多行输入框（Enter 发送、Shift+Enter 换行）、回形针上传图片（也可拖拽/粘贴，带缩略图卡片）、
  **人格下拉**、模型/服务商下拉切换，同一行内还嵌了**权限预设**、**思考开关**、**思考强度**三个迷你下拉，改完立即生效
- **设置抽屉**（左侧齿轮或点右栏「环境 ›」）：
  - **自定义接口（OpenAI 兼容）**：直接手填 `base_url`（含 `/v1`）、API Key、路径，点「测试连通性」先验证，再保存即把整个后端换掉——会登记成 `providers` 里的 `custom` 档案，之后还能在下拉里切回来
  - 服务商、模型名、温度、最大输出 token、流式开关、搜索源与条数、系统提示词，保存后**立即生效、无需重启**
  - 工作目录与工具开关属于只读项，需改 `config.json` 后重启

### 后端接口

| 方法 | 路径 | 说明 |
| --- | --- | --- |
| GET | `/` | 单页前端 |
| GET | `/api/config` | 服务商列表、当前模型、工具、计划、用量、历史条数 |
| POST | `/api/chat` | 对话，返回 **SSE** 流：`delta`（文本增量）/ `reasoning`（思维链增量）/ `tool_delta`（工具参数生成中，含 `name` 与 `bytes`）/ `tool`（工具执行完成）/ `plan`（计划变更）/ `done`（用量）/ `error` |
| POST | `/api/settings` | 运行期改设置：`base_url`/`api_key`/`path`（自定义端点）、模型、温度、输出上限、流式、搜索源、提示词 |
| POST | `/api/test` | 探测任意 OpenAI 兼容端点是否可用（GET `{base_url}/models`），返回 ok/status/message |
| POST | `/api/provider` | 切换服务商 `{"provider":"ollama"}` |
| POST | `/api/persona` | 人格：`{"action":"switch"\|"save"\|"delete", ...}`，改动即时生效并写回 `config.json` |
| POST | `/api/reset` | 清空会话与计划 |

SSE 事件示例：

```
event: delta
data: {"text":"我是"}

event: tool
data: {"name":"run_command","args":"{\"command\":\"ls -a\"}","result":"..."}

event: done
data: {"text":"...","prompt_tokens":3794,"completion_tokens":181}
```

### Markdown 表格

模型输出表格时按标准 Markdown 渲染：表头渐变底色、斑马纹、悬停高亮、**数字列自动右对齐**（`---:`）、居中对齐（`:---:`）、单元格内支持行内代码与加粗、超宽表格横向滚动。

兼容两种不太规整的写法：表头前粘着一段（如模型把思考尾巴和表格挤在一行）会自动拆成段落 + 表格；缺列时补空单元格。

### 调样式

```bash
./scripts/preview.sh build/ui.png   # 用示例数据渲染并截图，不依赖后端
```

脚本会生成 `build/preview/index.html`（注入示例对话），有 Chrome 时自动截图，方便在没有浏览器交互的环境里核对视觉效果。

## 出错时怎么定位（诊断体系）

以前出错只会在界面上留一行"请求失败"，看不到原因。现在三层都补上了：

### 1. 界面上直接给原因

错误以红色卡片显示，包含：**错误类型 → 一句话可能原因 → 原始错误（含 request_id）**，并带三个按钮：

| 按钮 | 作用 |
| --- | --- |
| 复制诊断信息 | 一次性复制时间/类型/模型/地址/原始错误，方便贴给别人 |
| 查看日志 | 弹出最近 300 行服务端日志（可复制、可刷新） |
| 重试 | 用同样内容重发，不用重打 |

错误类型映射（服务端 `describeError()` 分类）：

| kind | 触发 | 给出的排查方向 |
| --- | --- | --- |
| `auth` | 401 / 403 | API Key 无效或权限不足 |
| `balance` | 402 | 账户余额不足 |
| `rate_limit` | 429 | 触发限流，稍后重试或降低上下文 |
| `not_found` | 404 | base_url 是否含 `/v1`、path 是否正确 |
| `upstream` | 5xx | 服务商故障（已自动重试过） |
| `network` | 连接失败/超时 | 网络或代理问题；前端连不上后端时也会明确提示"进程可能已退出" |

### 2. 服务端全量日志

每个请求都有记录，写到 `./.agent_web.log`（同时打 stderr）：

```
[13:49:50] INFO  → POST /api/chat (48B)
[13:49:54] ERROR 对话失败 kind=auth HTTP 401: {"error":{"message":"Authentication Fails ... request_id: 767e5474"}}
[13:50:00] WARN  端口 8787 已被占用，尝试 8788
[13:50:04] ERROR 对话失败 kind=not_found HTTP 404: {"error":{"message":"Not Found (request_id: fddd)"}}
```

配套两个接口：

- `GET /api/health` — 进程是否活着、端口、模型、key 是否配置、日志路径
- `GET /api/logs?n=300` — 最近 N 行日志（界面「查看日志」调的就是它）

### 3. 端口冲突自动顺延

以前端口被占用只往 stderr 打一行就退出，后台跑时完全看不到。现在会自动尝试 8788、8789…（最多 10 个），并把**实际地址**打印在终端、写进日志；界面连不上时会提示去终端看真实端口。

## 思考过程与历史会话

### 思维链（reasoning）

DeepSeek 的思考模式**默认就是开的**，思维链通过 `reasoning_content` 与正文并列返回。现在的处理：

- 流式解析 `delta.reasoning_content`，Web 端以**可折叠的「已思考 N 字」区块**实时展示，答案开始输出时自动折叠
- CLI 以暗色 `(思考中)` 前缀打到 stderr，不干扰正文
- **关键修复**：官方要求「请求携带 `tools` 时，历史每一轮的 `reasoning_content` 必须完整回传」，否则 API 返回 **400**。现在 assistant 消息会连同 `reasoning_content` 一起入库并回传
- 开关：`--thinking auto|enabled|disabled`、`--reasoning-effort low|high|max`，或在 Web 设置面板里切（`thinking` / `reasoning_effort` 也可写进 `config.json`）

### 历史会话

- 每轮对话结束自动落盘到 `.agent_sessions/<id>.json`（含消息、计划、服务商与模型）
- 刷新页面会自动拉 `/api/history` **重放当前会话**（含思考块与工具卡片）
- 右栏「会话」列出最近 100 个会话（标题取首条用户消息、时间、消息条数），点一下即切换；「新建 +」开新会话
- 接口：`GET /api/history`、`GET /api/sessions`、`POST /api/session/open`、`POST /api/session/new`

## 已知崩溃已修复（重要）

如果你之前遇到"用着用着就出错、还不知道为什么"，根因找到了并且已修复：

```
terminate called after throwing an instance of 'nlohmann::json::detail::type_error'
what(): [json.exception.type_error.316] invalid UTF-8 byte at index 40: 0xE2
→ 进程 SIGABRT
```

**原因**：保存会话时把标题按**字节**截断到 40（`substr(0, 40)`），中文被切成半个字符；`json.dump()` 遇到非法 UTF-8 抛异常，未捕获 → 整个 Web 服务崩溃。只要消息超过约 13 个汉字就必崩，浏览器端只看到"网络错误"。

**修复**：

| 层面 | 做法 |
| --- | --- |
| 截断 | 所有截断改用 `truncateUtf8()`（按字符边界回退），标题/工具结果/错误体全量替换 |
| 序列化 | 落盘与错误响应统一用 `dump(..., error_handler_t::replace)`，非法字节只替换不抛 |
| 兜底 | 每个连接线程包 `try/catch`，任何异常只让**当次请求**返回 500，进程不再被杀 |
| 回归 | `tests/utf8_test.cpp`：对中英文/emoji 语料在**每一个字节长度**上验证截断后仍是合法 UTF-8，并复现"截断 + dump"场景 |

## 多语言 / 多厂家 / MCP / Windows

### 英文界面

设置抽屉右上角 **中 / EN**，选择记在 localStorage（刷新保持）。中文文案集中在 `web/index.html` 的 `I18N` 字典里，加语言只需增一套键值；服务端错误按 `kind` 在本地映射成英文提示，不依赖英文模型输出。

### 15 家服务商预置

`config.example.json` 已带常见厂家（全部走 OpenAI 兼容端点，填 key 即用）：

DeepSeek / OpenAI / Google Gemini / 智谱 GLM / 通义千问 DashScope / Moonshot Kimi / 硅基流动 / OpenRouter / 火山方舟 Ark / Groq / Mistral / xAI Grok / Ollama / LM Studio / vLLM

界面「从预设添加」选一家即自动填好 `base_url` 与模型名；`api_key` 支持 `$ENV` 占位，不必写进文件。

### MCP（Model Context Protocol）

支持通过 **stdio + JSON-RPC** 接入任意 MCP 服务端，工具自动变成 Agent 工具（命名 `mcp__<server>__<tool>`）：

```json
"mcp": {
  "servers": [
    {
      "name": "filesystem",
      "command": "npx",
      "args": ["-y", "@modelcontextprotocol/server-filesystem", "/home/me/project"],
      "env": {},
      "timeout_sec": 30
    },
    { "name": "stub", "command": "python3", "args": ["tests/mcp_server_stub.py"] }
  ]
}
```

- 启动时完成 `initialize` 握手 → `tools/list` 分页拉取 → 注册进工具表
- 调用走 `tools/call`，`isError` 会作为错误返回给模型
- 单个服务端启动失败不影响其他工具，状态在 `/api/config` 的 `mcp` 字段与界面「MCP 服务端」区块里可见
- 测试：`tests/mcp_test.cpp`（握手 / 发现 / 调用 / 错误传播 / 坏配置）+ `tests/mcp_server_stub.py`

### Windows

见 [`WINDOWS.md`](WINDOWS.md)。Windows 分支可用 `./scripts/check_win32.sh` 做静态检查（桩头文件语法/类型检查，已通过并据此修掉 `<io.h>` 缺失与 5 处 `localtime_r`）；真实编译仍需在 Windows 上进行。平台差异（`fork/exec` vs `CreateProcess`、BSD socket vs Winsock、`SIGINT` vs 控制台 Ctrl 事件、readline）全部收敛到 `include/agent/platform.hpp`，业务代码无平台分支。**Windows 分支代码已编写但本机无工具链，未编译验证**，文档里列了最小验证步骤。

## 技能（Skills）

把"怎么做好某类任务"沉淀成可复用的技能包，模型按需加载，不必每次重新交代流程。

### 技能包结构

```
skills/
├── commit-message/SKILL.md     # 目录形式（推荐）：frontmatter + 正文
├── code-review/SKILL.md
├── release-notes/SKILL.md
├── security-audit/SKILL.md
└── my-skill.md                 # 单文件形式也行（无 frontmatter 时用文件名做技能名）
```

`SKILL.md` 用 YAML frontmatter 声明元信息，正文就是执行步骤：

```markdown
---
name: commit-message
description: 根据当前改动生成符合 Conventional Commits 规范的提交信息
---

# 生成提交信息
1. 用 run_command 看改动：git status --short / git diff --stat
2. 判断类型映射前缀（feat/fix/refactor/docs/test/chore/perf）
3. 按 <type>(<scope>): <描述> 输出，首行 ≤ 72 字符
```

### 工作方式

1. 启动时扫描 `skills/`（配置 `"skills": {"enabled": true, "dir": "skills"}`）
2. 只把 **name + description** 注入系统提示词，几乎不占上下文
3. 模型判断任务匹配时调用 `use_skill(name)`，拿到完整步骤再执行
4. 技能里的动作仍走正常工具与授权流程（技能不会绕过权限分级）

技能是**图标栏里的一个按钮**，点一下在右侧展开技能面板（和齿轮展开设置是同一个位置，互斥）：

```
收起态                     展开态（点 ✦）
┌────┬──────────────┐      ┌────┬─────────────────┬────────────┐
│ 承 │              │      │ 承 │ 技能       中/EN │            │
│ ＋ │              │      │ ＋ │ ┌─────────────┐ │            │
│ ≡  │    对话区     │  →   │ ≡  │ │skill-creator│ │   对话区    │
│ ⚙  │              │      │ ⚙  │ │commit-msg   │ │            │
│ ✦⁵ │              │      │ ✦⁵ │ │code-review  │ │            │
└────┴──────────────┘      │    │ └─────────────┘ │            │
                            │    │   创建技能       │            │
                            └────┴─────────────────┴────────────┘
```

- **✦ 按钮**：右上角小徽标显示技能数量；展开时按钮高亮，再点一次收起
- 面板里点技能卡片 → 弹窗预览完整 `SKILL.md`（只读、markdown 渲染）；底部「创建技能」
- **⚙ 齿轮**：在同一个位置展开设置面板（服务商/模型/采样/思考/搜索/提示词/关于），与技能面板互斥
- `Esc` 收起；右栏「环境 ›」等同于点齿轮
- CLI 里 `/skills` 查看，接口 `GET /api/skill?name=<x>` 取详情

### 内置 6 个技能

| 技能 | 用途 |
| --- | --- |
| `skill-creator` | **元技能**：按规范创建新技能（命名/结构/验收） |
| `commit-message` | 按 Conventional Commits 生成提交信息 |
| `code-review` | 按清单审查代码 / diff，输出分级问题 |
| `release-notes` | 把提交整理成面向用户的发布说明 |
| `security-audit` | 密钥泄漏、危险调用、路径边界、默认配置的静态检查 |
| `explain-to-beginner` | 把技术笔记改写成零基础读者能看懂的讲解（如承自己创建的示范） |

### 让如承自己造技能

左侧「技能」面板右上角 **＋**，会自动在输入框里预填"用 skill-creator 技能帮我创建一个新技能，它要能处理："，接上你的需求即可。

`skill-creator` 规定了一套流程：先问清三件事（解决什么问题 / 触发词 / 输入输出）→ 用 kebab-case 命名 → 按固定结构写 `SKILL.md`（frontmatter + 步骤 + 输出模板 + 注意）→ 跑 `./build/skills_test skills` 验证 → 提醒需要重启生效。**技能不会被绕过授权**，写文件仍是 medium 级需自确认。

加技能不用改代码：在 `skills/` 下新建目录 + `SKILL.md` 即可（重启或换会话生效）。

## 作为库使用

```cmake
add_subdirectory(path/to/My\ Agent)          # 或 cmake --install build --prefix dist 后 find_library
target_link_libraries(your_app PRIVATE agent_core)
```

```cpp
#include "agent/agent.hpp"

agent::AgentOptions opts;                    // 全部默认值 = deepseek-flash + bing 搜索
opts.llm.base_url = "https://api.deepseek.com";
opts.llm.model    = "deepseek-flash";
opts.llm.api_key  = std::getenv("DEEPSEEK_API_KEY");
opts.system_prompt = "你是一名严谨的技术编辑，回答给出链接。";
opts.search.provider = agent::SearchProvider::Bing;

agent::Agent bot(opts);
std::cout << bot.run("DeepSeek 最新模型是什么？");   // 内部自动完成 工具调用->回灌->回答
```

一行版：`agent::ask("问题", opts)`。运行期还能 `setModel` / `setBaseUrl` / `setSystemPrompt` / `setSearchConfig` / `addTool`。完整示例见 `examples/custom_call.cpp`。

## 自己写 `.cpp` 时怎么编译

新建的文件直接 `gcc xxx.cpp` 会报 `agent/agent.hpp: 没有那个文件或目录` —— 因为少了头文件搜索路径。三种正确打开方式：

```bash
# 方式一（最省事）：单文件编译+运行，路径参数全自动
./scripts/run_one.sh examples/kaljf.cpp

# 方式二：放进 examples/ 后由 CMake 建目标（文件名即目标名）
cmake --build build --target kaljf && ./build/kaljf

# 方式三：手写完整命令（等价于 run_one.sh 内部做的事）
g++ -std=c++20 -O2 -o build/kaljf examples/kaljf.cpp \
  -Iinclude \
  -Ithird_party/sysroot/usr/include \
  -Ithird_party/sysroot/usr/include/x86_64-linux-gnu \
  build/libagent_core.a /usr/lib/x86_64-linux-gnu/libcurl.so.4
```

编辑器里也有红波浪线的话：仓库已带 `.vscode/c_cpp_properties.json`（指向 `build/compile_commands.json`）和 `.vscode/tasks.json`（构建/运行当前文件）。CLion、clangd 直接认 `compile_commands.json`，重新 `cmake -S . -B build` 即可。

## 注册自定义工具

```cpp
bot.addTool({"word_count", "统计字符数。",
             nlohmann::json{{"type","object"},
                            {"properties", {{"text", {{"type","string"}}}}},
                            {"required", nlohmann::json::array({"text"})}},
             [](const nlohmann::json& args) {
                 return "字符数: " + std::to_string(args.value("text","").size());
             }});
```

内置工具：`get_current_time`、`read_file`、`list_dir`（后两者限制在工作目录内，越界直接拒绝）。

## 环境变量

`DEEPSEEK_API_KEY` / `OPENAI_API_KEY` / `RUCHENG_API_KEY`、`RUCHENG_BASE_URL`、`RUCHENG_MODEL`、`RUCHENG_SYSTEM_PROMPT`、`RUCHENG_SEARCH_PROVIDER`、`TAVILY_API_KEY`、`SEARX_URL`。

## 无 key 也能验证（本地 stub）

```bash
python3 tests/stub_server.py 8765 &
RUCHENG_BASE_URL=http://127.0.0.1:8765 RUCHENG_API_KEY=dummy ./build/custom_call
./build/rucheng --base-url http://127.0.0.1:8765 --key dummy --prompt "现在几点？"
```

## 代码结构

```
include/agent/agent.hpp        AgentOptions / Agent / ask()
include/agent/llm_client.hpp   OpenAI 兼容 chat 调用
include/agent/search.hpp       搜索源配置与 4 种实现
include/agent/approval.hpp     权限分级（low/medium/high/blocked）+ 审批回调 + 审计
include/agent/shell.hpp        命令分类与执行（run_command）
include/agent/interrupt.hpp    Ctrl+C 中断标志
include/agent/vision.hpp       图片 → data URL 内容块
include/agent/plan.hpp         任务清单（update_plan）
include/agent/web_server.hpp   内嵌 HTTP 服务（Web UI + SSE）
include/agent/mcp.hpp          MCP 客户端（stdio + JSON-RPC）
include/agent/skills.hpp       技能注册表（SKILL.md 扫描 + use_skill）
include/agent/platform.hpp     平台抽象（子进程/管道/socket/中断）
include/agent/tools.hpp        工具注册表 + 内置工具 + write_file
include/agent/config.hpp       JSON 配置 / 环境变量 / 脱敏打印
src/*.cpp                      实现
examples/hello_agent.cpp       最小模板（复制即可改成自己的程序）
examples/custom_call.cpp       完整调用示例
tests/stub_server.py           本地假 LLM（无 key 验证工具循环）
tests/search_probe.cpp         搜索源探针
tests/batch_test.cpp           批量调用单测（paths/files/commands）
tests/provider_test.cpp        服务商档案单测（环境变量/切换/headers）
tests/interrupt_test.cpp       中断路径测试（杀子进程/标志复位）
tests/vision_test.cpp          多模态单测（base64/MIME/内容块/体积限制）
tests/plan_test.cpp            任务规划单测（校验/渲染/JSON/工具行为）
tests/mcp_test.cpp             MCP 客户端测试
tests/skills_test.cpp          技能系统测试
skills/                        技能包（每个目录一个 SKILL.md）
tests/utf8_test.cpp            UTF-8 截断回归（历史崩溃）
tests/mcp_server_stub.py       假 MCP 服务端（stdio JSON-RPC）
web/index.html                 Web 前端单页（Markdown/流式/工具卡片）
scripts/preview.sh             前端预览截图脚本
scripts/backup_clean.sh        生成无痕干净备份（校验无 key/无会话）
tests/policy_test.cpp          权限分级单测（37 条用例）
tests/shell_exec_test.cpp      执行器边界测试（超时/截断/脱敏/退出码）
```

## 已知限制

- **命令分级是文本启发式**：不解析引号与变量展开，刻意构造的绕过（`bash -c "$(…)"`）仍可能骗过判定；`--allow-high` 会整道闸门打开。真隔离需内核级沙箱（Landlock），属待办。
- **尚无内核沙箱**：文件写入与命令执行靠路径校验 + 进程组终止 + 超时 + 输出上限约束，不是内核强制。
- **Bing 抓取依赖页面结构**：改版或被风控会解析失败（`./build/search_probe` 可直接看出）。
- **单进程会话**：会话状态在进程内，多标签并发会串行化，不适合多人共用。
- **上下文裁剪按字符估算**：不是精确 token 计数，极端情况下会多裁或少裁。
- **无 root 环境的依赖获取**：新增系统库仍走 `scripts/setup_deps.sh` 的 `apt-get download` + `dpkg-deb -x` 路线。
- **macOS CI 为参考性检查**：独立工作流 `macos.yml`（手动/每周），不阻断主 CI；原因见 `WINDOWS.md`。

## 许可证

以 **Apache-2.0** 发布，见 [`LICENSE`](LICENSE)；第三方组件归属见 [`NOTICE`](NOTICE)。

- 本仓库**不附带** libcurl / nlohmann-json 的二进制或头文件，由 `scripts/setup_deps.sh` 现取；
  它们分别是 curl license 与 MIT
- **GNU readline（GPL-3.0）默认关闭**，以保证发布物是干净的 Apache-2.0。需要 ↑↓ 历史记录：

  ```bash
  cmake -S . -B build -DRUCHENG_USE_READLINE=ON
  ```

  ⚠️ 开启后你的构建产物因链接 GPL 组件需按 **GPL-3.0** 分发；默认构建则不受此约束
  （CLI 退化为普通 `getline`，功能不受影响，只是没有方向键历史）

### 发布打包

```bash
./scripts/package_release.sh          # 生成 dist/rucheng-<版本>-src.tar.gz + SHA256SUMS
```

脚本会校验：必需文件齐全、无 API key、无会话记录、无运行时文件、LICENSE 完整。
