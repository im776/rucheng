// 版本比较 / 权限预设 / 运行期切换 测试
#include <iostream>
#include <string>

#include "agent/agent.hpp"
#include "agent/updater.hpp"

namespace {
int failures = 0;
void expect(bool cond, const std::string& what) {
    std::cout << (cond ? "  ✓ " : "  ✗ ") << what << "\n";
    if (!cond) ++failures;
}
}  // namespace

int main() {
    using namespace agent;

    std::cout << "=== 语义化版本比较 ===\n";
    expect(compareVersions("0.4.0", "0.4.0") == 0, "相同版本相等");
    expect(compareVersions("0.5.0", "0.4.0") == 1, "0.5.0 > 0.4.0");
    expect(compareVersions("0.4.1", "0.4.0") == 1, "补丁号更大");
    expect(compareVersions("1.0.0", "0.99.99") == 1, "主版本号优先");
    expect(compareVersions("v0.4.0", "0.4.0") == 0, "忽略 v 前缀");
    expect(compareVersions("0.4.0", "0.4") == 0, "缺省补零");
    expect(compareVersions("0.4.0", "0.5.0") == -1, "旧版本更小");

    std::cout << "\n=== 权限预设解析 ===\n";
    expect(toString(PermissionPreset::ReadOnly) == "readonly", "readonly 序列化");
    expect(toString(PermissionPreset::Standard) == "standard", "standard 序列化");
    expect(toString(PermissionPreset::Trusted) == "trusted", "trusted 序列化");
    expect(permissionPresetFromString("readonly") == PermissionPreset::ReadOnly, "解析 readonly");
    expect(permissionPresetFromString("trusted") == PermissionPreset::Trusted, "解析 trusted");
    expect(permissionPresetFromString("allow-high") == PermissionPreset::Trusted, "别名 allow-high");
    expect(permissionPresetFromString("乱写") == PermissionPreset::Standard, "未知值回退 standard");

    std::cout << "\n=== 运行期切换权限（影响工具表）===\n";
    {
        AgentOptions opts;
        opts.llm.api_key = "dummy";      // 构造 Agent 不需要真实 key
        opts.enable_search_tool = false; // 去掉网络相关工具，便于计数
        Agent bot(opts);

        auto names = bot.tools().names();
        auto has = [&](const std::string& n) {
            for (const auto& x : names) if (x == n) return true;
            return false;
        };
        expect(has("write_file") && has("run_command"), "standard：含写文件与命令执行");
        const size_t standard_count = names.size();

        bot.setPermissionPreset(PermissionPreset::ReadOnly);
        names = bot.tools().names();
        expect(!has("write_file"), "readonly：禁用 write_file");
        expect(!has("run_command"), "readonly：禁用 run_command");
        expect(names.size() < standard_count, "readonly 工具数变少（" +
                                                  std::to_string(names.size()) + " < " +
                                                  std::to_string(standard_count) + "）");
        expect(bot.permissionPreset() == PermissionPreset::ReadOnly, "预设状态已更新");

        bot.setPermissionPreset(PermissionPreset::Trusted);
        names = bot.tools().names();
        expect(has("write_file") && has("run_command"), "trusted：恢复写与执行");
        expect(bot.options().shell.allow_high_without_approval, "trusted：高权限免认证已开");

        bot.setPermissionPreset(PermissionPreset::Standard);
        expect(!bot.options().shell.allow_high_without_approval,
               "standard：高权限免认证已关");
    }

    std::cout << "\n" << (failures == 0 ? "全部通过 ✅" : "有失败 ❌")
              << "（失败数: " << failures << "）\n";
    return failures == 0 ? 0 : 1;
}
