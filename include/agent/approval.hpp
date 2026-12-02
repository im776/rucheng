#pragma once
#include <cstddef>
#include <functional>
#include <string>

namespace agent {

// 权限分级：
//   Low     - 只读操作（ls/cat/git status...），自动放行
//   Medium  - 写文件、执行命令、联网，需要 AI 自己确认（显式声明目的）
//   High    - 写入隐藏文件（.env/.git/config/.bashrc...），需要用户认证
//   Blocked - 高危破坏性操作，永不执行
enum class Privilege { Low, Medium, High, Blocked };

std::string toString(Privilege p);
Privilege privilegeFromString(const std::string& s);

// 是否需要"AI 自己确认"（Medium 及以上，Blocked 除外）
bool needsSelfConfirm(Privilege p);

// 是否需要"用户认证"（High）
bool needsUserAuth(Privilege p);

// 审批回调：返回 true 表示用户同意
using ApprovalFn =
    std::function<bool(const std::string& what, Privilege level, const std::string& reason)>;

// 判断路径是否为"隐藏文件/目录"（任一路径分量以 . 开头，"." ".." 除外）
bool isHiddenPath(const std::string& path);

// 按字节上限截断，但不切断 UTF-8 多字节字符
std::string truncateUtf8(const std::string& s, std::size_t max_bytes);

// 把相对路径限制在 workspace 内，越界抛 std::runtime_error
std::string resolveWorkspacePath(const std::string& root, const std::string& path);

// 追加一行 JSON 审计记录；path 为空则跳过
void appendAudit(const std::string& path, const std::string& action, const std::string& target,
                 Privilege level, const std::string& decision, const std::string& detail,
                 int exit_code);

}  // namespace agent
