// MCP 客户端测试：握手、工具发现、工具调用、错误传播
#include <iostream>
#include <string>

#include "agent/mcp.hpp"
#include "agent/tools.hpp"

namespace {
int failures = 0;
void expect(bool cond, const std::string& what) {
    std::cout << (cond ? "  ✓ " : "  ✗ ") << what << "\n";
    if (!cond) ++failures;
}
}  // namespace

int main(int argc, char** argv) {
    using namespace agent;
    const std::string server_script = argc > 1 ? argv[1] : "tests/mcp_server_stub.py";

    std::cout << "=== 启动 MCP 服务端 ===\n";
    McpServerConfig cfg;
    cfg.name = "stub";
    cfg.command = "python3";
    cfg.args = {server_script};
    cfg.timeout_sec = 20;

    McpClient client(cfg);
    std::string err;
    const bool started = client.start(&err);
    expect(started, "initialize 握手成功" + (started ? "" : "：" + err));
    if (!started) {
        std::cout << "\n无法继续（需要 python3 与 stub 脚本）\n";
        return 1;
    }

    std::cout << "\n=== 工具发现 ===\n";
    std::string list_err;
    const auto tools = client.listTools(&list_err);
    expect(tools.size() == 3, "发现 3 个工具（实际 " + std::to_string(tools.size()) + "）");
    bool has_echo = false, has_schema = false;
    for (const auto& t : tools) {
        if (t.name == "echo") has_echo = true;
        if (t.name == "add" && t.input_schema.contains("properties")) has_schema = true;
    }
    expect(has_echo, "包含 echo 工具");
    expect(has_schema, "inputSchema 被保留");

    std::cout << "\n=== 工具调用 ===\n";
    {
        std::string call_err;
        const std::string out = client.callTool("echo", {{"text", "你好 MCP"}}, &call_err);
        expect(call_err.empty(), "echo 无错误");
        expect(out.find("echo: 你好 MCP") != std::string::npos, "echo 返回文本正确：" + out);
    }
    {
        std::string call_err;
        const std::string out = client.callTool("add", {{"a", 17}, {"b", 25}}, &call_err);
        expect(out.find("42") != std::string::npos, "add 返回 42（实际：" + out + "）");
    }
    {
        std::string call_err;
        const std::string out = client.callTool("fail", {{"reason", "测试错误"}}, &call_err);
        expect(!call_err.empty(), "isError 被识别为错误");
        expect(out.empty(), "错误时无正常输出");
    }
    {
        std::string call_err;
        client.callTool("no_such_tool", nlohmann::json::object(), &call_err);
        expect(!call_err.empty(), "未知工具返回错误");
    }

    std::cout << "\n=== 注册到 ToolRegistry ===\n";
    {
        ToolRegistry reg;
        McpRegistry registry;
        const auto statuses = registry.attach({cfg}, &reg);
        expect(statuses.size() == 1 && statuses[0].ok, "attach 成功");
        expect(statuses[0].tool_count == 3, "状态里记录工具数 3");

        const auto names = reg.names();
        bool found = false;
        for (const auto& n : names) {
            if (n == "mcp__stub__echo") found = true;
        }
        expect(found, "工具以 mcp__<server>__<tool> 命名注册");
        const std::string out = reg.execute("mcp__stub__echo", {{"text", "via registry"}});
        expect(out.find("echo: via registry") != std::string::npos, "通过 registry 调用成功");
    }

    std::cout << "\n=== 坏配置不应崩溃 ===\n";
    {
        ToolRegistry reg;
        McpRegistry registry;
        McpServerConfig bad;
        bad.name = "broken";
        bad.command = "definitely-not-a-real-binary-xyz";
        const auto statuses = registry.attach({bad}, &reg);
        expect(statuses.size() == 1 && !statuses[0].ok, "启动失败被记录为错误状态");
        expect(!statuses[0].error.empty(), "错误信息非空：" + statuses[0].error);
    }

    client.stop();
    std::cout << "\n" << (failures == 0 ? "全部通过 ✅" : "有失败 ❌")
              << "（失败数: " << failures << "）\n";
    return failures == 0 ? 0 : 1;
}
