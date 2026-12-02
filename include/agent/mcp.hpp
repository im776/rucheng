#pragma once
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent/approval.hpp"
#include "agent/platform.hpp"
#include "agent/tools.hpp"

namespace agent {

// MCP 服务端暴露的一个工具
struct McpToolInfo {
    std::string name;
    std::string description;
    nlohmann::json input_schema = nlohmann::json::object();
};

// 一个 MCP 服务端配置（stdio 传输）
struct McpServerConfig {
    std::string name;                        // 前缀，工具名会变成 mcp__<name>__<tool>
    std::string command;                     // 可执行文件
    std::vector<std::string> args;           // 参数
    std::map<std::string, std::string> env;  // 追加的环境变量
    bool enabled = true;
    int timeout_sec = 30;
    std::string cwd;
};

// 单个 MCP 服务端连接（stdio + JSON-RPC 2.0，行分隔）
class McpClient {
public:
    explicit McpClient(McpServerConfig cfg);
    ~McpClient();

    McpClient(const McpClient&) = delete;
    McpClient& operator=(const McpClient&) = delete;

    // 启动进程并完成 initialize 握手
    bool start(std::string* error);

    // 拉取服务端工具清单（name/description/inputSchema）
    std::vector<McpToolInfo> listTools(std::string* error);

    // 调用工具，返回文本结果
    std::string callTool(const std::string& tool_name, const nlohmann::json& args,
                         std::string* error);

    const McpServerConfig& config() const { return cfg_; }
    bool alive() const { return child_ && child_->started(); }
    void stop();

private:
    nlohmann::json request(const std::string& method, const nlohmann::json& params,
                           std::string* error);
    bool writeLine(const std::string& line, std::string* error);
    bool readLine(std::string* line, int timeout_sec);

    McpServerConfig cfg_;
    std::unique_ptr<platform::ChildProcess> child_;
    long long next_id_ = 1;
    std::mutex mutex_;
    std::string read_buffer_;
};

// 汇总多个 MCP 服务端，转成 Agent 工具
class McpRegistry {
public:
    struct ServerStatus {
        std::string name;
        bool ok = false;
        std::string error;
        int tool_count = 0;
    };

    // 启动所有服务端并把工具注册进 registry；返回各服务端状态
    std::vector<ServerStatus> attach(const std::vector<McpServerConfig>& servers,
                                     ToolRegistry* registry);

    static std::vector<McpServerConfig> serversFromJson(const nlohmann::json& j);

private:
    std::vector<std::unique_ptr<McpClient>> clients_;
};

}  // namespace agent
