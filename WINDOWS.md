# Windows 移植说明

> 状态（已做静态检查）：**Linux 侧 10 套测试全绿；Windows 分支已通过桩头文件语法/类型检查（`./scripts/check_win32.sh`），但尚未用真实 MinGW/MSVC 工具链编译验证。**
>
> 本机没有 Windows 工具链（MinGW 全套约 100MB+，当前网络下不划算），所以采用「桩头文件语法检查」代替：用 `tests/win32_stub/` 冒充 `windows.h` / `winsock2.h` / `io.h`，打开 `-D_WIN32` 编译平台层与中断层。这个检查**已经抓到一个真实 bug**（`_isatty`/`_fileno` 缺 `<io.h>`），说明它有效——但它不能替代真正的链接验证。

## 移植做了什么

原来的代码有多处 POSIX 专属实现，现在收敛到一个平台层 `include/agent/platform.hpp` + `src/platform.cpp`：

| 能力 | Linux / macOS | Windows |
| --- | --- | --- |
| 子进程 + 管道 | `fork` / `execvp` / `pipe` / `poll` | `CreateProcessA` / `CreatePipe` / `PeekNamedPipe` |
| 进程树终止 | `kill(-pgid, SIGKILL)` | `TerminateProcess` |
| 网络监听/收发 | BSD socket + `poll` | Winsock2 `socket` / `select` 轮询 `PeekNamedPipe` 风格 |
| Ctrl+C 中断 | `signal(SIGINT)` | `SetConsoleCtrlHandler` |
| 终端检测 | `isatty(STDIN_FILENO)` | `_isatty(_fileno(stdin))` |
| 行编辑历史 | GNU readline（可选） | 不可用，自动退化为普通 `getline` |
| 环境变量脱敏 | `unsetenv` 敏感变量 | 构造 `CreateProcessA` 的 env block 时跳过 |

业务代码（Agent 循环、工具、权限分级、搜索、MCP、HTTP、前端）**没有任何平台分支**，只依赖标准库 + libcurl。

## 构建步骤（推荐 MSYS2 / MinGW-w64）

```bash
# 在 MSYS2 MinGW64 shell 里
pacman -S mingw-w64-x86_64-gcc mingw-w64-x86_64-cmake mingw-w64-x86_64-make \
          mingw-w64-x86_64-curl mingw-w64-x86_64-nlohmann-json

cd /path/to/rucheng
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/rucheng.exe                 # 终端模式
./build/rucheng.exe --web 8787       # Web UI
```

## 构建步骤（Visual Studio 2022 + vcpkg）

```powershell
vcpkg install curl:x64-windows nlohmann-json:x64-windows
cmake -S . -B build -A x64 `
      -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
cmake --build build --config Release
.\build\Release\rucheng.exe --web 8787
```

CMake 已自动处理 Windows 差异：链接 `ws2_32`、定义 `NOMINMAX` / `WIN32_LEAN_AND_MEAN` / `_WIN32_WINNT=0x0601`、跳过 readline。

## Windows 上的行为差异

| 项 | 说明 |
| --- | --- |
| 命令执行 | `run_command` 走 `cmd.exe /c`，不是 `/bin/sh -c`；判定规则同 POSIX（`find`/`git`/重定向等逻辑不变，但 Windows 下没有 `find`，多为 `dir`/`findstr`） |
| 文件保护 | 路径边界校验用 `std::filesystem::weakly_canonical`，跨平台有效；但没有 Linux 那样的 `rlimit` 资源限制（原实现已改为进程组终止 + 超时 + 输出上限） |
| 中断 | Ctrl+C 通过 Ctrl 事件置标志位：中止进行中的 HTTP 请求、终止正在跑的命令 |
| 行编辑 | 无 readline：`↑` 不能翻历史，其余功能正常 |
| 依赖安装 | `scripts/setup_deps.sh` 是 Ubuntu 的 `apt-get download` 路线，Windows 请用 MSYS2/vcpkg |

## 检查结果（`./scripts/check_win32.sh`）

```
==> 检查 Windows 专属实现文件
  platform.cpp             ✓ 通过
  interrupt.cpp            ✓ 通过
==> 检查全部业务代码不含 POSIX 专属头文件
  ✓ 仅 platform.cpp 包含 POSIX 头文件
==> 检查 POSIX 专属函数是否有未收敛的调用
  ✓ 无未收敛的 POSIX 调用
```

这次检查实际修掉的问题：

| 问题 | 说明 |
| --- | --- |
| `_isatty` / `_fileno` 缺 `<io.h>` | MSVC 下这两个在 `io.h`，原代码只包含 `<cstdio>`，真机编译会报未声明 |
| `localtime_r` 直接使用（5 处） | POSIX 专属，MSVC 只有 `localtime_s`；已收敛为 `platform::localTime()`，两个分支各自实现 |
| `HANDLE` / `HLOCAL` 语义 | 桩头文件对齐真实 Win32（`void*` + STRICT 语义），避免误判 |

## 仍未验证（需要在 Windows 机器上确认）

1. 真实工具链编译与链接（MinGW-w64 / MSVC + vcpkg 的 curl、nlohmann-json）
2. `CreateProcessA` 的 env block 构造、`PeekNamedPipe` 轮询读的实际行为
3. `web_server.cpp` 的 Winsock 运行行为（`SOCKET` 为 `uintptr_t`）
4. MCP 服务端在 Windows 上通常要 `command` 指向 `node.exe` 或 `.cmd`（`npx` 是脚本）

建议先在 Windows 上跑这三个最小验证：

```powershell
.\build\rucheng.exe --prompt "只回答两个字：通了"     # HTTP + TLS
.\build\rucheng.exe --show-config                      # 配置
.\build\rucheng.exe --web 8787                         # 监听 + 前端
```

## CI 中 macOS 的状态

`macos-13 · clang` 目前标记为 **advisory（参考性检查）**：

- 失败不会让 CI 变红，但仍会运行并显示结果
- 原因：GitHub 免费额度下 macOS 运行器经常长时间排队，甚至分配不到机器
  （`The job was not acquired by Runner of type hosted`），与代码质量无关
- 一旦确认 macOS 测试稳定通过，在 `.github/workflows/ci.yml` 里把该矩阵项的
  `advisory: true` 改成 `false` 即可恢复强制检查
