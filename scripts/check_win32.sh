#!/usr/bin/env bash
# 在 Linux 上对 Windows 专属分支做**语法与类型检查**（不是真编译，也不链接）
#
# 原理：用 tests/win32_stub/ 里的桩头文件冒充 windows.h / winsock2.h / io.h，
# 打开 -D_WIN32 编译平台层与中断层，抓出 Windows 分支里的拼写错误、
# 参数个数/类型错误、漏写的语句等问题。
#
# 真正的 MinGW / MSVC 构建仍需在 Windows 上做（见 WINDOWS.md）。
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SYS="$ROOT/third_party/sysroot/usr"
STUB="$ROOT/tests/win32_stub"
OUT="$ROOT/build/win32_check"
mkdir -p "$OUT"

echo "==> 检查 Windows 专属实现文件"
FILES=("$ROOT/src/platform.cpp" "$ROOT/src/interrupt.cpp")

FAIL=0
for f in "${FILES[@]}"; do
    printf '  %-24s ' "$(basename "$f")"
    if g++ -std=c++20 -fsyntax-only -D_WIN32 \
        -I"$STUB" -I"$ROOT/include" -I"$SYS/include" -I"$SYS/include/x86_64-linux-gnu" \
        -include "$STUB/msvc_shims.h" \
        -Wall -Wextra "$f" 2> "$OUT/$(basename "$f").err"; then
        if [ -s "$OUT/$(basename "$f").err" ]; then
            echo "有警告（见 $OUT/$(basename "$f").err）"
            head -5 "$OUT/$(basename "$f").err" | sed 's/^/      /'
        else
            echo "✓ 通过"
        fi
    else
        echo "✗ 失败"
        head -20 "$OUT/$(basename "$f").err" | sed 's/^/      /'
        FAIL=1
    fi
done

echo
echo "==> 检查全部业务代码不含 POSIX 专属头文件"
LEAK=$(grep -rn -E '^\s*#include <(unistd|sys/|poll|arpa/|netinet/|fcntl|signal)\.?[a-z]*\.h>' \
        "$ROOT/src" "$ROOT/include" 2>/dev/null \
        | grep -v -e 'src/platform.cpp' -e 'src/sandbox.cpp')
if [ -n "$LEAK" ]; then
    echo "  ✗ 泄漏："
    echo "$LEAK" | sed 's/^/      /'
    FAIL=1
else
    # platform.cpp（进程/网络抽象）与 sandbox.cpp（Linux Landlock，非 Linux 走空实现）
    # 是仅有的两个允许出现 POSIX 头的文件
    echo "  ✓ 仅 platform.cpp / sandbox.cpp 包含 POSIX 头文件"
fi

echo "==> 检查 POSIX 专属函数是否有未收敛的调用"
CALLS=$(grep -rn -E '\b(fork|execvp|waitpid|setpgid|localtime_r|unsetenv|setrlimit|popen)\s*\(' \
        "$ROOT/src" "$ROOT/include" 2>/dev/null | grep -v 'src/platform.cpp')
if [ -n "$CALLS" ]; then
    echo "  ✗ 仍有未收敛调用："
    echo "$CALLS" | sed 's/^/      /'
    FAIL=1
else
    echo "  ✓ 无未收敛的 POSIX 调用"
fi

if [ $FAIL -ne 0 ]; then
    echo
    echo "结论：Windows 分支存在需要修复的问题"
    exit 1
fi
echo
echo "结论：Windows 分支语法/类型检查通过（未与真实 Win32 SDK 链接验证）"
