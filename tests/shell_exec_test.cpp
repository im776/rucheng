// ShellRunner 执行器边界测试：超时、输出截断、环境变量脱敏、退出码、工作目录
#include <cstdlib>
#include <iostream>
#include <string>

#include <filesystem>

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

    ShellConfig cfg;
    cfg.workspace_root = ".";
    cfg.audit_log_path = "/dev/null";

    std::cout << "=== 超时控制 ===\n";
    {
        ShellConfig c = cfg;
        c.timeout_sec = 1;
        ShellRunner r(c);
        const auto res = r.run("sleep 5", true, "测试超时");
        expect(res.timed_out, "sleep 5 在 1 秒后被杀掉");
        expect(res.exit_code != 0, "超时后退出码非 0");
    }

    std::cout << "\n=== 输出截断 ===\n";
    {
        ShellConfig c = cfg;
        c.max_output_bytes = 2000;
        ShellRunner r(c);
        const auto res = r.run("yes AAAAAAAA | head -c 500000", true, "测试截断");
        expect(res.truncated, "超长输出被判定截断");
        expect(res.output.size() <= 2000, "输出被限制在 2000 字节内（实际 " +
                                              std::to_string(res.output.size()) + "）");
    }

    std::cout << "\n=== 环境变量脱敏 ===\n";
    {
        setenv("DEMO_API_KEY", "super-secret-value", 1);
        setenv("NORMAL_VAR", "visible-value", 1);
        ShellRunner r(cfg);
        const auto res = r.run("env", true, "检查环境变量");
        expect(res.output.find("super-secret-value") == std::string::npos,
               "含 KEY 的环境变量已剥离子进程");
        expect(res.output.find("visible-value") != std::string::npos,
               "普通环境变量仍保留");
        unsetenv("DEMO_API_KEY");
        unsetenv("NORMAL_VAR");
    }

    std::cout << "\n=== 退出码 ===\n";
    {
        ShellRunner r(cfg);
        expect(r.run("exit 3", true, "测试退出码").exit_code == 3, "exit 3 返回 3");
        expect(r.run("true", true, "成功命令").exit_code == 0, "true 返回 0");
    }

    std::cout << "\n=== 工作目录 ===\n";
    {
        ShellRunner r(cfg);
        const auto res = r.run("pwd", true, "确认工作目录");
        const std::string here = std::filesystem::current_path().filename().string();
        expect(!here.empty() && res.output.find(here) != std::string::npos,
               "命令在 workspace_root 下执行（期望路径含 " + here + "）");
    }

    std::cout << "\n=== 未确认的 medium 命令不执行 ===\n";
    {
        ShellRunner r(cfg);
        const auto res = r.run("touch should_not_exist_demo.txt", false, "");
        expect(!res.executed, "未设置 self_confirmed 时拒绝执行");
    }

    std::cout << "\n=== 高权限无审批者时拒绝 ===\n";
    {
        ShellRunner r(cfg);  // 没有 approver
        const auto res = r.run("echo X=1 > .demo_hidden", true, "隐藏写入");
        expect(!res.executed, "无审批者时 high 命令被拒绝");
        expect(res.note.find("认证") != std::string::npos, "拒绝原因提到认证");
    }

    std::cout << "\n" << (failures == 0 ? "全部通过 ✅" : "有失败 ❌")
              << "（失败数: " << failures << "）\n";
    return failures == 0 ? 0 : 1;
}
