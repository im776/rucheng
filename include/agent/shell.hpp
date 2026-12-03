#pragma once
#include <cstddef>
#include <string>

#include <nlohmann/json.hpp>

#include "agent/approval.hpp"
#include "agent/sandbox.hpp"
#include "agent/tools.hpp"

namespace agent {

struct CommandCheck {
    Privilege level = Privilege::Medium;
    std::string reason;  // 判定依据，用于向用户解释
};

// 判定一条 shell 命令的权限级别（保守策略：不认识的一律 Medium）
CommandCheck classifyCommand(const std::string& command);

struct CommandResult {
    bool executed = false;
    bool approved = false;   // 高权限是否通过用户认证
    int exit_code = -1;
    bool timed_out = false;
    bool truncated = false;
    Privilege level = Privilege::Medium;
    std::string output;
    std::string note;
};

struct ShellConfig {
    bool enabled = true;
    std::string workspace_root = ".";
    int timeout_sec = 30;
    std::size_t max_output_bytes = 100000;
    ApprovalFn approver;                     // 交互式认证（CLI 注入）
    bool allow_high_without_approval = false;  // 显式放开高权限（危险）
    std::string audit_log_path;              // 空则写 <workspace>/.agent_audit.log
    bool sanitize_env = true;                // 子进程剥掉含 KEY/TOKEN/SECRET 的变量
    SandboxConfig sandbox;                   // 子进程沙箱（Landlock）

    nlohmann::json toJson() const;
    static ShellConfig fromJson(const nlohmann::json& j);
};

class ShellRunner {
public:
    explicit ShellRunner(ShellConfig cfg);

    // self_confirmed / purpose 由工具层在"AI 自己确认"环节填入
    CommandResult run(const std::string& command, bool self_confirmed = false,
                      const std::string& purpose = "");

    const ShellConfig& config() const { return cfg_; }

private:
    bool approve(const std::string& command, Privilege level, const std::string& reason);
    void audit(const std::string& command, Privilege level, const std::string& decision,
               const std::string& detail, int exit_code);
    CommandResult execute(const std::string& command);

    ShellConfig cfg_;
};

// 注册到 ToolRegistry 的 run_command 工具
Tool makeShellTool(ShellConfig cfg);

}  // namespace agent
