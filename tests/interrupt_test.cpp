// 中断路径测试：g_interrupted 置位后，shell 子进程应立即被杀死
#include <chrono>
#include <iostream>
#include <thread>

#include "agent/interrupt.hpp"
#include "agent/shell.hpp"

namespace {
int failures = 0;
void expect(bool cond, const std::string& what) {
    std::cout << (cond ? "  ✓ " : "  ✗ ") << what << "\n";
    if (!cond) ++failures;
}
}  // namespace

int main() {
    using namespace agent;
    std::cout << "=== 中断信号处理器 ===\n";
    {
        expect(g_interrupted == 0, "初始未中断");
        bool fired = false;
        std::signal(SIGINT, [](int) { g_interrupted = 1; });
        std::raise(SIGINT);
        fired = g_interrupted != 0;
        expect(fired, "raise(SIGINT) 后标志置位");
        clearInterrupt();
        expect(g_interrupted == 0, "clearInterrupt 后复位");
    }

    std::cout << "\n=== 中断时杀掉正在运行的子进程 ===\n";
    {
        ShellConfig cfg;
        cfg.workspace_root = ".";
        cfg.timeout_sec = 60;          // 故意设长，只有中断能提前结束它
        cfg.audit_log_path = "/dev/null";

        CommandResult result;
        const auto start = std::chrono::steady_clock::now();
        std::thread worker([&cfg, &result] {
            ShellRunner runner(cfg);
            result = runner.run("sleep 20", true, "测试中断杀掉子进程");
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(800));
        g_interrupted = 1;             // 等价于用户按了 Ctrl+C
        worker.join();
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() -
                                                                 start)
                .count();

        expect(elapsed < 5000, "命令被提前结束（耗时 " + std::to_string(elapsed) + " ms）");
        expect(!result.timed_out, "不是走的超时分支");
        expect(result.note.find("中断") != std::string::npos,
               "结果说明是被用户中断（note: " + result.note + "）");
        clearInterrupt();
    }

    std::cout << "\n=== 中断后普通命令仍可执行 ===\n";
    {
        ShellConfig cfg;
        cfg.workspace_root = ".";
        cfg.audit_log_path = "/dev/null";
        ShellRunner runner(cfg);
        const auto r = runner.run("echo alive", true, "确认中断后仍可用");
        expect(r.executed && r.output.find("alive") != std::string::npos, "命令恢复正常执行");
    }

    std::cout << "\n" << (failures == 0 ? "全部通过 ✅" : "有失败 ❌")
              << "（失败数: " << failures << "）\n";
    return failures == 0 ? 0 : 1;
}
