# 如承 (Rucheng) — English

[中文文档](README.md) · **English** · [Website](https://im776.github.io/rucheng/en.html)

[![Release](https://img.shields.io/github/v/release/im776/rucheng)](https://github.com/im776/rucheng/releases/latest)
[![CI](https://github.com/im776/rucheng/actions/workflows/ci.yml/badge.svg)](https://github.com/im776/rucheng/actions/workflows/ci.yml)
[![License](https://img.shields.io/badge/license-Apache--2.0-blue.svg)](LICENSE)
[![C++](https://img.shields.io/badge/C%2B%2B-20-00599C.svg)]()
[![Dependencies](https://img.shields.io/badge/deps-libcurl%20%2B%20nlohmann--json-green.svg)]()

A C++20 Agent core: the `agent_core` static library plus a CLI. **Base URL, model, system prompt, search source and skills are all configurable** — use it as a command-line tool or embed it into another C++ program.

The built-in persona is **Rucheng** (如承) — a senior software engineer as your coding partner: writes and reads code, debugs, and verifies results by actually running them. Change it by editing `system_prompt`, keep **several switchable personas** (see "Personas"), and run commands inside a **Landlock sandbox** (see "Command sandbox").

## Environment status (already configured)

| Item | Status |
| --- | --- |
| Compiler | g++ 13.3.0 (C++20/23) |
| Build | CMake 3.28.3 + GNU Make |
| HTTP/TLS | libcurl 8.5.0 (headers from `third_party/sysroot`, runtime uses system `libcurl.so.4`) |
| JSON | nlohmann/json 3.11.3 |
| Network | `api.deepseek.com`, `cn.bing.com`, `api.tavily.com` reachable; `api.openai.com` blocked on this host |
| Privileges | **No root** (sudo disabled by no-new-privileges) → dependencies come from `apt-get download` + `dpkg-deb -x` |

## Quick start

```bash
export DEEPSEEK_API_KEY="sk-..."   # your key
./scripts/build.sh

./build/rucheng                              # interactive
./build/rucheng --prompt "what time is it?"   # one-shot
./build/rucheng --model deepseek-v4-pro \
                 --system-prompt "You are a poet" \
                 --base-url https://your-gateway.example.com
./build/rucheng --web 8787                    # web UI
./build/search_probe "keyword" bing            # probe a search backend
```

## Default model: `deepseek-flash`

Per the [official DeepSeek docs](https://api-docs.deepseek.com/quick_start/pricing), the current model ids are **`deepseek-flash`** (DeepSeek-V4.1-Flash-1017) and `deepseek-v4-pro`. Legacy ids (`deepseek-v4-flash`, `deepseek-v4-flash-vision-exp`) are marked retired — still accepted, but served by Flash. This project defaults to `deepseek-flash`.

## Four customizable dimensions

| What | CLI | Config file | In code |
| --- | --- | --- | --- |
| Base URL | `--base-url` `--path` `--provider` | `providers` / `base_url` / `path` | `opts.llm.base_url` |
| Model | `--model` | `model` | `opts.llm.model` |
| System prompt | `--system-prompt` / `--system-prompt-file` | `system_prompt` / `prompt` | `opts.system_prompt` |
| Search | `--search` `--search-key` `--search-url` `--max-results` `--no-search` | `search.{provider,api_key,endpoint,max_results}` | `opts.search` |
| Persona | `--persona` `--list-personas` | `personas` / `persona` | `opts.personas` |

Sampling: `--temperature`, `--max-tokens`. Provider-specific fields pass through `extra_body`.

## Personas (multiple system prompts, switchable)

A persona is a named system prompt plus a one-line description. Add, edit, delete and switch at any time —
switching replaces the system message, so **the very next turn** speaks in the new persona without restarting.

```json
{
  "persona": "如承",
  "personas": [
    {"name": "如承", "description": "coding partner", "system_prompt": "You are Rucheng…"},
    {"name": "Tutor", "description": "explains to beginners", "system_prompt": "Explain with plain analogies."},
    {"name": "Reviewer", "description": "only finds problems", "system_prompt": "You are a strict code reviewer…"}
  ]
}
```

| Entry point | How |
| --- | --- |
| CLI | `--persona Tutor` at startup; `--list-personas` to list them |
| Interactive | `/persona` lists, `/persona Tutor` switches |
| Web UI | persona dropdown at the far left of the composer row; Settings → Persona to create/rename/delete/edit |
| Config file | top-level `personas` + `persona` (the active one) |

Notes:

- **The built-in persona is a persona like any other**: without `personas`, `system_prompt` becomes one
  persona (named "如承" by default, or whatever `"persona"` says). It can be renamed, re-prompted, switched,
  and deleted once a second persona exists — nothing is special-cased. Saving any persona change writes it
  into `config.json` along with the rest
- Edits made in the UI are **written back to `config.json`** (other fields preserved), so personas survive a restart;
  if the write fails you get a warning but the change still applies
- `--system-prompt X` overrides the active persona's prompt for this run only (never persisted)
- Switching personas keeps the conversation history; only the system message changes

## Swappable providers

Define any number of OpenAI-compatible services in `config.json`:

```json
{
  "provider": "deepseek",
  "providers": {
    "deepseek": { "base_url": "https://api.deepseek.com", "model": "deepseek-flash",
                  "api_key": "$DEEPSEEK_API_KEY" },
    "ollama":   { "base_url": "http://127.0.0.1:11434/v1", "model": "qwen2.5-coder",
                  "api_key": "ollama" },
    "gateway":  { "base_url": "https://gw.example.com/v1", "model": "deepseek-flash",
                  "api_key": "$GATEWAY_API_KEY",
                  "headers": { "X-Org-Id": "$GATEWAY_ORG" } }
  }
}
```

Each profile can set `base_url` / `model` / `api_key` / `path` / `headers` / `temperature` / `max_tokens` / `extra_body`.

```bash
./build/rucheng --list-providers          # list, * marks the active one
./build/rucheng --provider ollama         # pick at startup
./build/rucheng --test-api                # probe the endpoint (GET /models)
```

Hot-swap at runtime from the web UI (`/provider ollama` equivalent via the sidebar) — context is preserved.

### Design details

- **No secrets in the file**: `api_key`, `base_url` and `headers` values accept `$VAR` / `${VAR}` expansion
- **Custom headers** for gateways needing `X-Api-Key` / `X-Org-Id`
- Top-level `base_url` / `model` / `api_key` still work and override the active profile

## Search backends (pluggable)

| provider | Key needed | Notes |
| --- | --- | --- |
| `bing` (default) | No | Scrapes `cn.bing.com`; works on this host without registration |
| `tavily` | Yes | `--search tavily --search-key tvly-xxx` |
| `searx` | No | Self-hosted SearXNG: `--search-url https://your-searx` (needs `format=json`) |
| `custom` | Optional | Any JSON endpoint; URL template may contain `{query}` |
| `none` | — | Disable search |

`custom` accepts three container shapes (`results` / `items` / `data`) and common field names.

## Permission presets (three tiers)

The security model is three presets instead of a pile of switches. Switchable via CLI, config file
or the UI, effective immediately:

| Preset | Tools | Privileged commands | When |
| --- | --- | --- | --- |
| `readonly` | read-only (read/list/search/vision/skills/plan) | **writes and shell disabled** | reviewing code, no changes allowed |
| `standard` (default) | all | write/exec/network need **AI self-confirm**; hidden files need **user auth** | everyday work |
| `trusted` | all | **no approval** for privileged ops | throwaway sandbox only, **not for daily use** |

```bash
./build/rucheng --permission readonly
./build/rucheng --permission trusted      # dangerous, same as --allow-high
```

In the web UI you can switch right inside the composer's bottom row (`Access ▾ Reasoning ▾ effort ▾`); a
warning badge appears for non-standard presets, and the status line under the composer spells out the live
policy — e.g. "read-only commands auto · write/exec/network self-confirmed · hidden files need auth ·
sandbox: writes to workspace/temp only · network allowed" — turning orange when the sandbox is off or
unsupported. Click that line to open Settings. Always enforced regardless of preset: the destructive
command denylist, workspace boundary, per-command timeout and output cap, child-process env
sanitization, and the audit log.

## Command sandbox (Landlock, on by default)

Permission presets decide **whether a command may run**; the sandbox decides **what that process can touch**.
The two are independent layers.

Every `run_command` child (and all of its descendants) is constrained by
[Landlock](https://docs.kernel.org/userspace-api/landlock.html) right before `exec` — kernel-enforced,
and the process cannot lift it:

| Capability | Inside the sandbox |
| --- | --- |
| Reads / exec | unrestricted (builds and toolchains keep working) |
| Writes / deletes / creates | **only** the workspace, `/tmp`, `/var/tmp`, `/dev/shm`, `~/.cache`, `~/.npm`, `~/.cargo`, `~/.rustup`, `~/.gradle`, `~/.m2`, `~/go/pkg`, `~/.local/share` |
| Writing `~/.ssh`, `~/.bashrc`, other projects, `/etc` | **rejected by the kernel (EACCES)** |
| TCP connect/bind | allowed by default; blocking needs Landlock ABI 4+ |

```bash
./build/rucheng --sandbox auto            # default: enable when the kernel supports it
./build/rucheng --sandbox strict          # refuse to run commands if unsupported (fail closed)
./build/rucheng --sandbox off             # off — same rights as the agent process
./build/rucheng --sandbox-net off         # block networking inside the sandbox (ABI 4+)
```

Config file and UI work too:

```json
{
  "sandbox": {
    "mode": "auto",
    "allow_network": true,
    "extra_writable": ["/data/build-cache"]
  }
}
```

Shorthands `"sandbox": "off"` and `"sandbox": true` are accepted. In the UI it lives under
**Settings → Command sandbox** (with an "allow network" switch), and the Environment panel on the right shows
the live status (`Landlock ABI v8` …). The interactive CLI has `/sandbox`.

**Scope, stated honestly**: reads are not restricted — build tools must read system headers and toolchain
config under `$HOME`, and a hard read allowlist breaks normal development. So this prevents *wrong or
unauthorized writes*, not *secret reads*; a read allowlist is the next step.
On macOS/Windows the probe reports "unsupported": `auto` runs commands normally and the UI says so,
`strict` refuses to run them.

Verified locally (Linux 7.0, Landlock ABI v8): writing inside the workspace succeeds without the sandbox and is
denied with it; writing inside the workspace, `2>/dev/null`, reading system files and `cmake --build` all still work.

## Auto-update

```bash
./build/rucheng --check-update     # query GitHub Releases and compare versions
./build/rucheng --self-update      # download the platform binary and replace itself (.bak kept)
./build/rucheng --no-update-check  # disable the background startup check
```

- A **background check** runs at startup (non-blocking); a single line is printed only when newer
- The web UI shows a "new version available · view release" bar (`GET /api/update`)
- Replacement only happens on an explicit `--self-update`, never silently

## Web UI opens the browser automatically

```bash
./build/rucheng --web            # opens the default browser after binding
./build/rucheng --web --no-open  # server only (headless / remote hosts)
```

## Command execution & privilege tiers (`run_command` / `write_file`)

| Level | Scope | Approval | Examples |
| --- | --- | --- | --- |
| `low` | read-only | auto | `ls`, `cat`, `grep`, `git status` |
| `medium` | write a normal file / execute / network | **AI self-confirm**: must pass `purpose` + `confirm=true`, otherwise rejected with guidance | `make`, `g++`, `curl`, `git commit` |
| `high` | write hidden files/dirs | **user authentication**: interactive y/N or token; denied in non-interactive mode | `echo X > .env`, `touch .git/config` |
| `blocked` | destructive | never executed | `sudo`, `mkfs`, `rm -rf /`, `dd of=/dev/sda`, `curl … \| sh`, `/etc/passwd` |

Classification is a **conservative heuristic**: commands are split on `|`, `&&`, `;`; unknown commands fall back to `medium`.

### Hard limits of the executor

- Working directory pinned to `workspace_root`; file tools reject `..` escapes
- Per-command timeout (default 30s) → process group is killed
- Output capped (100KB), then the process is terminated
- **Environment sanitization**: variables containing `KEY`/`TOKEN`/`SECRET`/`PASSWORD` are not passed to children
- **Audit log** `.agent_audit.log` records every `executed` / `denied` / `blocked` / `needs_self_confirm`

## Batch & parallel (fewer round trips)

Every tool accepts both single and batch parameters:

| Tool | Single | Batch |
| --- | --- | --- |
| `read_file` | `path` | `paths: []` (≤50); use `offset`/`limit` for large files |
| `edit_file` | — | exact `old_string` → `new_string` replacement (preferred for code edits) |
| `list_dir` | `path` | `paths: []` |
| `write_file` | `path` + `content` | `files: [{path, content}]` (≤30) |
| `run_command` | `command` | `commands: []` (≤20, sequential) |
| `web_search` | `query` | `queries: []` (≤5, merged) |
| `update_plan` | — | full task list replacement with status tracking |

Read-only calls issued in the same turn run **in parallel**; batches containing writes/exec/network stay **sequential**.

### Authorization semantics for batches

- One `blocked` command in a batch → **the whole batch is rejected**
- Mixed `write_file` batches prompt **once** for hidden files; denied ones are skipped, normal ones still written

## Reliability & experience

### Streaming and retries

- SSE streaming on by default (`--no-stream` to disable)
- **Tool calls stream too**: progress is visible while the model is still generating arguments
  - CLI: `[工具生成中] #1 write_file … 616 bytes` — literal CLI output (in-place refresh, throttled to 120ms)
  - Web UI: a dashed "generating…" card with a live byte counter and animated bar, replaced by the
    real tool card once the arguments are complete
  - No more "frozen UI" while the model writes a few hundred lines of file content
- Automatic retry with exponential backoff for network errors and 429/5xx (`max_retries`, `retry_base_ms`)
- Falls back to whole-body JSON parsing if a gateway ignores `stream=true`

### Context and usage

- Trims the oldest history once `context_max_chars` (default 180000) is exceeded, keeping `context_keep_recent` (default 12)
- Per-turn token usage is shown; `/usage` prints the running total

### Interaction

- GNU readline in a TTY: history with ↑/↓, persisted to `.agent_history`
- Pipe/script input falls back to plain `getline`
- `/save [file]` and `/load [file]` persist sessions; `/skills` lists skills; `/plan` shows the task list; `/audit` shows the audit log
- **Ctrl+C** aborts the in-flight request and kills the running child process

### Multimodal

```bash
./build/rucheng --prompt "What is in this image?" --image screenshot.png
```

Images are inlined as base64 data URLs (png/jpg/webp/gif, 8MB each); `deepseek-flash` supports vision.

In the Web UI you never type a path: click the **paperclip** in the composer, **drag** files onto it, or **paste**
a screenshot with Ctrl+V. Each image becomes a **thumbnail chip** (name + size + one-click remove) above the
textarea, and the sent thumbnails appear inside your message bubble. Images ride only the current turn; inline
data URLs are replaced by a placeholder in session files and `/api/history` so nothing bloats with base64.

## Task planning (`update_plan`)

For multi-step work Rucheng maintains a task list and updates it as it goes:

```
Task list (1/4 done)
  ✓ 1. Inspect project structure
  ▶ 2. Create examples/xxx.cpp   ← in progress
  ○ 3. Compile and run
  ○ 4. Clean up
```

- Whole-table replacement semantics (`pending` / `in_progress` / `done` / `failed`)
- Only for tasks needing 3+ steps across multiple tool calls; trivial questions get no plan
- The plan is saved with the session

## Web UI (embedded, zero dependencies)

The C++ binary serves HTTP itself; the frontend is a single `web/index.html` (no build step, no CDN):

```bash
./build/rucheng --web          # http://127.0.0.1:8787/
./build/rucheng --web 9000     # custom port
```

Layout:

```
┌────┬──────────────────────────────┐
│ 承 │                              │
│ ＋ │                              │
│ ≡  │        conversation          │
│ ⚙  │                              │
│ ✦⁵ │  ← one skills button         │
└────┴──────────────────────────────┘
```

- **✦ button**: expands the skills panel to the right (badge shows the count); clicking again collapses it
- **⚙ gear**: expands the settings panel in the same slot (mutually exclusive with skills)
- Chat: markdown rendering (headings, lists, **tables**, quotes, links), code blocks with **syntax highlighting + copy + collapse**
- Tool calls render as collapsible cards; the task list and reasoning fold out inline
- Right panel: environment, tools, MCP servers, plan progress, context usage, current prompt

### Backend endpoints

| Method | Path | Purpose |
| --- | --- | --- |
| GET | `/` | single-page frontend |
| GET | `/api/config` | providers, model, tools, skills, plan, usage, MCP status |
| GET | `/api/skill?name=x` | full `SKILL.md` body (preview) |
| POST | `/api/chat` | chat, returns **SSE**: `delta` (text) / `reasoning` (chain of thought) / `tool_delta` (tool arguments streaming, with `name` + `bytes`) / `tool` (tool finished) / `plan` / `done` / `error` |
| POST | `/api/settings` | runtime settings: `base_url`/`api_key`/`path`, model, temperature, max tokens, stream, thinking, search, prompt |
| POST | `/api/test` | probe any OpenAI-compatible endpoint (`GET {base_url}/models`) |
| POST | `/api/provider` | switch provider |
| POST | `/api/persona` | personas: `{"action":"switch"\|"save"\|"delete", ...}`, applied live and persisted to `config.json` |
| GET | `/api/history` · `/api/sessions` · `POST /api/session/open` · `POST /api/session/new` | session replay and management |
| GET | `/api/health` · `/api/logs` | health check and recent log lines |

### Markdown tables

Headers with gradient background, zebra rows, hover highlight, **numeric columns right-aligned** (`---:`), centered (`:---:`), inline code and bold inside cells, horizontal scrolling for wide tables. Also handles a header glued to prose and missing cells.

### Iterating on the UI

```bash
./scripts/preview.sh build/ui.png            # render with sample data
./scripts/preview.sh build/s.png settings    # settings panel
./scripts/preview.sh build/sk.png skills     # skills panel
./scripts/preview.sh build/en.png en         # English UI
```

## Diagnosing failures

1. **The UI explains the cause** — red card with error kind, a suggested fix, the raw error (including `request_id`), plus buttons: copy diagnostics / view logs / retry
2. **Full server log** — every request and error is written to `./.agent_web.log`:

```
[13:49:50] INFO  → POST /api/chat (48B)
[13:49:54] ERROR 对话失败 kind=auth HTTP 401: {... request_id: 767e5474}
[13:50:00] WARN  端口 8787 已被占用，尝试 8788
```

3. **Port conflicts auto-advance** — 8787 → 8788 → … (up to 10), the real URL is printed and logged

Error kinds: `auth` / `balance` / `rate_limit` / `not_found` / `upstream` / `network` / `retry_exhausted`.

## Reasoning and history

- DeepSeek thinking mode is **on by default**; the chain of thought arrives in `reasoning_content`
- Shown as a collapsible "已思考 N 字" block (auto-collapses when the answer starts)
- **Important**: when a request carries `tools`, every historical `reasoning_content` must be sent back or the API returns **400**; assistant messages now persist it
- Switch: `--thinking auto|enabled|disabled`, `--reasoning-effort low|high|max`, or the settings panel
- Sessions auto-save to `.agent_sessions/<id>.json`; refreshing the page replays the current session; the sessions list lives in the right panel

## Fixed crash (important)

If you hit "it errors and I don't know why":

```
terminate called after throwing an instance of 'nlohmann::json::detail::type_error'
what(): [json.exception.type_error.316] invalid UTF-8 byte at index 40: 0xE2
→ SIGABRT
```

**Cause**: the session title was truncated by **bytes** (`substr(0, 40)`), splitting a Chinese character; `json.dump()` threw on the invalid UTF-8 and the uncaught exception killed the whole web server. Any message longer than ~13 Chinese characters crashed it; the browser only saw "network error".

**Fix**: byte-safe `truncateUtf8()` everywhere, `error_handler_t::replace` on serialization, per-connection `try/catch`, and `tests/utf8_test.cpp` which verifies truncation at **every byte length** for Chinese/emoji corpora.

## Provider presets, i18n UI, MCP, Windows

### 15 provider presets

`config.example.json` ships common vendors (all OpenAI-compatible — paste a key and go):

DeepSeek / OpenAI / Google Gemini / Zhipu GLM / Qwen DashScope / Moonshot Kimi / SiliconFlow / OpenRouter / Volcengine Ark / Groq / Mistral / xAI Grok / Ollama / LM Studio / vLLM

The settings panel's **"Add from preset"** fills `base_url` and model automatically; `api_key` supports `$ENV` placeholders.

### English UI

The `中 / EN` switch sits in the sidebar header; the choice is stored in localStorage. All UI strings live in the `I18N` dictionary inside `web/index.html`, and server error kinds are mapped to English hints client-side (no dependency on the model answering in English).

### MCP (Model Context Protocol)

Any MCP server over **stdio + JSON-RPC** becomes agent tools named `mcp__<server>__<tool>`:

```json
"mcp": {
  "servers": [
    { "name": "filesystem", "command": "npx",
      "args": ["-y", "@modelcontextprotocol/server-filesystem", "/home/me/project"] },
    { "name": "stub", "command": "python3", "args": ["tests/mcp_server_stub.py"] }
  ]
}
```

- Startup: `initialize` handshake → paginated `tools/list` → registered into the tool table
- Calls go through `tools/call`; `isError` results are propagated to the model as errors
- One failing server doesn't affect other tools; status is visible in `/api/config` (`mcp`) and the right panel
- Tests: `tests/mcp_test.cpp` + `tests/mcp_server_stub.py`

### Windows

See [`WINDOWS.md`](WINDOWS.md). All platform differences (`fork/exec` vs `CreateProcess`, BSD sockets vs Winsock, `SIGINT` vs console ctrl events, readline) are isolated in `include/agent/platform.hpp`; business code has zero platform branches.

`./scripts/check_win32.sh` performs a static check of the Windows branch using stub headers — it already caught a missing `<io.h>` and 5 direct `localtime_r` calls. **Real compilation still requires a Windows toolchain.**

### Fixed classification holes

Three bypasses found by attacking our own classifier were fixed, with regression cases:

| Command | Before | Now |
| --- | --- | --- |
| `find / -name '*.log' -delete` | `low` (auto-executed!) | `medium` |
| `find . -exec rm -f {} ;` | `low` | `medium` |
| `git config --global user.email x` | `low` | `medium` |
| `r''m -rf /home` (quote-spliced name) | `medium` | `medium` + explicit reason |

## Skills

Skills package "how to do this kind of task well" so the model loads them on demand.

```
skills/
├── commit-message/SKILL.md
├── code-review/SKILL.md
├── release-notes/SKILL.md
├── security-audit/SKILL.md
├── skill-creator/SKILL.md      # meta skill: create new skills
└── explain-to-beginner/SKILL.md
```

```markdown
---
name: commit-message
description: Generate a Conventional Commits message from current changes
---
# Steps
1. Inspect changes with run_command (read-only, auto-approved)
2. Map change type to a prefix (feat/fix/refactor/docs/test/chore/perf)
3. Output <type>(<scope>): <summary>, first line ≤ 72 chars
```

- Only `name` + `description` go into the system prompt; the body is loaded via `use_skill(name)` when needed
- Skills never bypass the authorization tiers
- **Creating skills**: `skill-creator` encodes the whole process (clarify goal/trigger/IO → kebab-case name → fixed structure → `./build/skills_test skills` → remind about restart)

## Using it as a library

```cmake
add_subdirectory(path/to/My\ Agent)
target_link_libraries(your_app PRIVATE agent_core)
```

```cpp
#include "agent/agent.hpp"

agent::AgentOptions opts;                    // defaults: deepseek-flash + bing search
opts.llm.base_url   = "https://api.deepseek.com";
opts.llm.model      = "deepseek-flash";
opts.llm.api_key    = std::getenv("DEEPSEEK_API_KEY");
opts.system_prompt  = "You are a meticulous technical editor.";
opts.search.provider = agent::SearchProvider::Bing;

agent::Agent bot(opts);
std::cout << bot.run("What is the latest DeepSeek model?");
```

One-liner: `agent::ask("question", opts)`. Runtime setters: `setModel` / `setBaseUrl` / `setSystemPrompt` / `setSearchConfig` / `setSampling` / `setThinking` / `addTool`.

## Compiling your own `.cpp`

```bash
./scripts/run_one.sh examples/kaljf.cpp      # compiles + runs, all flags handled
cmake --build build --target kaljf           # or: put it in examples/
```

## Registering custom tools

```cpp
bot.addTool({"word_count", "Count characters.",
             nlohmann::json{{"type","object"},
                            {"properties", {{"text", {{"type","string"}}}}},
                            {"required", nlohmann::json::array({"text"})}},
             [](const nlohmann::json& args) {
                 return "chars: " + std::to_string(args.value("text","").size());
             }});
```

## Environment variables

`DEEPSEEK_API_KEY` / `OPENAI_API_KEY` / `RUCHENG_API_KEY`, `RUCHENG_BASE_URL`, `RUCHENG_MODEL`, `RUCHENG_SYSTEM_PROMPT`, `RUCHENG_SEARCH_PROVIDER`, `TAVILY_API_KEY`, `SEARX_URL`, `RUCHENG_AUTH_TOKEN`.

## Testing without an API key

```bash
python3 tests/stub_server.py 8765 &
RUCHENG_BASE_URL=http://127.0.0.1:8765 RUCHENG_API_KEY=dummy ./build/custom_call
python3 tests/mcp_server_stub.py &            # fake MCP server
./build/mcp_test tests/mcp_server_stub.py
```

## Test suites

| Suite | Covers |
| --- | --- |
| `policy_test` | privilege classification (43 cases) |
| `shell_exec_test` | timeout, truncation, env sanitization, exit codes |
| `batch_test` | batch semantics (`paths` / `files` / `commands`) |
| `provider_test` | provider profiles, env expansion, switching |
| `interrupt_test` | Ctrl+C flag and child-process kill |
| `vision_test` | base64, MIME, content blocks, size limits |
| `plan_test` | task list validation, rendering, JSON round-trip |
| `utf8_test` | UTF-8 safe truncation (regression for the crash) |
| `mcp_test` | MCP handshake, tool discovery, calls, error propagation |
| `skills_test` | skill scanning, frontmatter, `use_skill` |

Plus `./scripts/check_win32.sh` for static checks of the Windows branch.

## Project layout

```
include/agent/*.hpp     public API (agent, llm_client, tools, search, shell, plan, skills, mcp, platform, ...)
src/*.cpp               implementation
web/index.html          single-page frontend
skills/                 skill packages (one SKILL.md per directory)
examples/               usage samples
tests/                  test suites + stub servers + Win32 stub headers
scripts/                build / deps / backup / preview / checks
WINDOWS.md              Windows porting notes
```

## Known limitations

- Command classification is a **text heuristic** — deliberately crafted obfuscation can still evade it; kernel-level sandboxing (Landlock) is the next step
- No kernel sandbox yet: `--allow-high` disables the gate entirely
- A single process holds the session state (single-user design); concurrent chats serialize
- Trimming is character-based, not token-exact

## License

Released under **Apache-2.0**, see [`LICENSE`](LICENSE). Third-party attributions are in [`NOTICE`](NOTICE).

- libcurl and nlohmann-json are **not vendored**; `scripts/setup_deps.sh` fetches their headers
  (curl license and MIT respectively)
- **GNU readline (GPL-3.0) is disabled by default** to keep the artifacts Apache-2.0 clean.
  Want arrow-key history?

  ```bash
  cmake -S . -B build -DRUCHENG_USE_READLINE=ON
  ```

  ⚠️ Enabling it makes your binary subject to **GPL-3.0** (combined-work rule). The default
  build is unaffected — the CLI just falls back to plain `getline`.

### Release packaging

```bash
./scripts/package_release.sh          # dist/rucheng-<version>-src.tar.gz + SHA256SUMS
```

The script verifies: required files present, no API keys, no session data, no runtime
artifacts, LICENSE intact.
