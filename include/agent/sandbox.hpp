#pragma once
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace agent {

// 沙箱档位
//   Off    ：不启用，子进程与主进程同权限
//   Auto   ：内核支持就启用，不支持则照常执行（只提示）
//   Strict ：内核不支持时拒绝执行命令（失败关闭）
enum class SandboxMode { Off, Auto, Strict };

std::string toString(SandboxMode mode);
SandboxMode sandboxModeFromString(const std::string& s, SandboxMode fallback = SandboxMode::Auto);

struct SandboxConfig {
    SandboxMode mode = SandboxMode::Auto;
    bool allow_network = true;            // false = 禁止 TCP bind/connect（Landlock ABI >= 4）
    std::vector<std::string> extra_writable;  // 额外允许写入的路径（配置文件里可加）
    std::vector<std::string> extra_readonly;  // 预留：当前实现不限制读

    nlohmann::json toJson() const;
    static SandboxConfig fromJson(const nlohmann::json& j);
};

struct SandboxStatus {
    bool supported = false;   // 当前内核/平台是否支持
    int abi = 0;              // Landlock ABI 版本，0 = 不支持
    std::string reason;       // 不支持的原因，或支持时的能力说明
    nlohmann::json toJson() const;
};

// 探测当前平台是否支持沙箱（不改变进程状态）
SandboxStatus probeSandbox();

// 在子进程 fork 之后、exec 之前调用，对该进程及其后代生效（不可逆）。
// 成功返回 true；失败把原因写入 error，由调用方决定拒绝执行还是照常跑。
// 实际策略：读/执行不限制，写入只允许工作目录、临时目录、构建缓存目录；
// allow_network=false 时禁止 TCP 连接与监听。
bool applySandbox(const SandboxConfig& cfg, const std::string& workspace, std::string* error);

// 默认允许写入的额外目录（临时/构建缓存），供文档与界面展示
std::vector<std::string> defaultWritablePaths(const std::string& workspace);

}  // namespace agent
