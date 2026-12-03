#include "agent/mcp.hpp"

#include "agent/version.hpp"

#include "agent/platform.hpp"

#include <chrono>
#include <cstring>
#include <sstream>
#include <vector>
#include <mutex>
#include <memory>
#include <algorithm>

namespace agent {
namespace {

constexpr const char* kProtocolVersion = "2024-11-05";

// 结果里提取可读文本：优先 content[].text，其次 structuredContent
std::string extractText(const nlohmann::json& result) {
    std::string out;
    if (result.contains("content") && result["content"].is_array()) {
        for (const auto& item : result["content"]) {
            if (!item.is_object()) continue;
            const std::string type = item.value("type", "");
            if (type == "text" && item.contains("text") && item["text"].is_string()) {
                out += item["text"].get<std::string>();
                if (!out.empty() && out.back() != '\n') out += "\n";
            } else if (type == "image") {
                out += "[图片内容已省略]\n";
            } else if (type == "resource") {
                out += "[资源引用]\n";
            }
        }
    }
    if (out.empty() && result.contains("structuredContent")) {
        out = result["structuredContent"].dump(2, ' ', false,
                                               nlohmann::json::error_handler_t::replace);
    }
    if (out.empty() && result.contains("content")) {
        out = result["content"].dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
    }
    return out.empty() ? "(无输出)" : out;
}

}  // namespace

McpClient::McpClient(McpServerConfig cfg) : cfg_(std::move(cfg)) {}

McpClient::~McpClient() { stop(); }

bool McpClient::writeLine(const std::string& line, std::string* error) {
    if (!child_ || !child_->started()) {
        if (error) *error = "进程未启动";
        return false;
    }
    const std::string payload = line + "\n";
    return child_->writeStdin(payload.data(), payload.size(), error);
}

bool McpClient::readLine(std::string* line, int timeout_sec) {
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(std::max(1, timeout_sec));
    while (true) {
        const auto pos = read_buffer_.find('\n');
        if (pos != std::string::npos) {
            *line = read_buffer_.substr(0, pos);
            read_buffer_.erase(0, pos + 1);
            if (!line->empty() && line->back() == '\r') line->pop_back();
            return true;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) return false;
        const auto remain =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
        char buf[8192];
        const long n =
            child_ ? child_->readSome(buf, sizeof(buf),
                                      static_cast<int>(std::min<long long>(remain, 200)))
                   : -1;
        if (n < 0) return false;  // EOF 或错误
        if (n == 0) continue;     // 本轮超时片段，继续等
        read_buffer_.append(buf, static_cast<std::size_t>(n));
        if (read_buffer_.size() > 8 * 1024 * 1024) return false;
    }
}

bool McpClient::start(std::string* error) {
    if (child_ && child_->started()) return true;
    if (cfg_.command.empty()) {
        if (error) *error = "未配置 command";
        return false;
    }

    child_.reset(new platform::ChildProcess());
    std::string spawn_err;
    if (!child_->spawn(cfg_.command, cfg_.args, cfg_.env, cfg_.cwd, {}, &spawn_err)) {
        if (error) *error = spawn_err;
        child_.reset();
        return false;
    }

    nlohmann::json init_params = {
        {"protocolVersion", kProtocolVersion},
        {"capabilities", nlohmann::json::object()},
        {"clientInfo", {{"name", "rucheng-agent"}, {"version", kVersion}}}};
    std::string handshake_err;
    const auto result = request("initialize", init_params, &handshake_err);
    if (result.is_null()) {
        if (error) *error = "initialize 失败: " + handshake_err;
        stop();
        return false;
    }
    writeLine(R"({"jsonrpc":"2.0","method":"notifications/initialized"})", nullptr);
    return true;
}

nlohmann::json McpClient::request(const std::string& method, const nlohmann::json& params,
                                  std::string* error) {
    std::lock_guard<std::mutex> lock(mutex_);
    const long long id = next_id_++;
    nlohmann::json msg = {{"jsonrpc", "2.0"}, {"id", id}, {"method", method}};
    if (!params.is_null()) msg["params"] = params;

    if (!writeLine(msg.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace), error)) {
        return nlohmann::json();
    }

    while (true) {
        std::string line;
        if (!readLine(&line, cfg_.timeout_sec)) {
            if (error) *error = "等待响应超时（" + method + "）";
            return nlohmann::json();
        }
        if (line.empty()) continue;
        const auto resp = nlohmann::json::parse(line, nullptr, false);
        if (resp.is_discarded()) continue;
        if (!resp.contains("id") || !resp["id"].is_number()) continue;  // 服务端通知
        if (resp["id"].get<long long>() != id) continue;                 // 其它请求的响应
        if (resp.contains("error") && !resp["error"].is_null()) {
            const auto& e = resp["error"];
            if (error) {
                *error = e.is_object()
                             ? e.value("message", std::string("服务端返回错误"))
                             : e.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
            }
            return nlohmann::json();
        }
        return resp.value("result", nlohmann::json::object());
    }
}

std::vector<McpToolInfo> McpClient::listTools(std::string* error) {
    std::vector<McpToolInfo> out;
    nlohmann::json cursor;
    while (true) {
        nlohmann::json params = nlohmann::json::object();
        if (!cursor.is_null()) params["cursor"] = cursor;
        const auto result = request("tools/list", params, error);
        if (result.is_null()) return out;
        if (result.contains("tools") && result["tools"].is_array()) {
            for (const auto& t : result["tools"]) {
                if (!t.is_object()) continue;
                McpToolInfo info;
                info.name = t.value("name", "");
                info.description = t.value("description", "");
                if (t.contains("inputSchema") && t["inputSchema"].is_object()) {
                    info.input_schema = t["inputSchema"];
                } else {
                    info.input_schema = {{"type", "object"},
                                         {"properties", nlohmann::json::object()}};
                }
                if (!info.name.empty()) out.push_back(std::move(info));
            }
        }
        if (result.contains("nextCursor") && result["nextCursor"].is_string() &&
            !result["nextCursor"].get<std::string>().empty()) {
            cursor = result["nextCursor"];
            continue;
        }
        break;
    }
    return out;
}

std::string McpClient::callTool(const std::string& tool_name, const nlohmann::json& args,
                                std::string* error) {
    const nlohmann::json params = {
        {"name", tool_name},
        {"arguments", args.is_object() ? args : nlohmann::json::object()}};
    const auto result = request("tools/call", params, error);
    if (result.is_null()) return "";
    if (result.contains("isError") && result["isError"].is_boolean() && result["isError"]) {
        if (error) *error = extractText(result);
        return "";
    }
    return extractText(result);
}

void McpClient::stop() {
    if (child_) {
        child_->closeStdin();
        child_->kill();
        child_.reset();
    }
    read_buffer_.clear();
}

std::vector<McpServerConfig> McpRegistry::serversFromJson(const nlohmann::json& j) {
    std::vector<McpServerConfig> out;
    const nlohmann::json* arr = nullptr;
    if (j.is_array()) {
        arr = &j;
    } else if (j.is_object() && j.contains("servers") && j["servers"].is_array()) {
        arr = &j["servers"];
    }
    if (!arr) return out;

    for (const auto& item : *arr) {
        if (!item.is_object()) continue;
        McpServerConfig cfg;
        cfg.name = item.value("name", "");
        cfg.command = item.value("command", "");
        cfg.enabled = item.value("enabled", true);
        cfg.timeout_sec = item.value("timeout_sec", 30);
        cfg.cwd = item.value("cwd", "");
        if (item.contains("args") && item["args"].is_array()) {
            for (const auto& a : item["args"]) {
                if (a.is_string()) cfg.args.push_back(a.get<std::string>());
            }
        }
        if (item.contains("env") && item["env"].is_object()) {
            for (auto it = item["env"].begin(); it != item["env"].end(); ++it) {
                if (it.value().is_string()) cfg.env[it.key()] = it.value().get<std::string>();
            }
        }
        if (cfg.name.empty() || cfg.command.empty()) continue;
        out.push_back(std::move(cfg));
    }
    return out;
}

std::vector<McpRegistry::ServerStatus> McpRegistry::attach(
    const std::vector<McpServerConfig>& servers, ToolRegistry* registry) {
    std::vector<ServerStatus> statuses;
    for (const auto& cfg : servers) {
        if (!cfg.enabled) continue;
        ServerStatus st;
        st.name = cfg.name;

        auto client = std::make_unique<McpClient>(cfg);
        std::string err;
        if (!client->start(&err)) {
            st.ok = false;
            st.error = err;
            statuses.push_back(st);
            continue;
        }
        std::string list_err;
        const auto tools = client->listTools(&list_err);
        if (tools.empty() && !list_err.empty()) {
            st.ok = false;
            st.error = list_err;
            client->stop();
            statuses.push_back(st);
            continue;
        }

        st.ok = true;
        st.tool_count = static_cast<int>(tools.size());
        statuses.push_back(st);

        if (registry != nullptr) {
            McpClient* raw = client.get();
            for (const auto& info : tools) {
                Tool t;
                t.name = "mcp__" + cfg.name + "__" + info.name;
                t.description =
                    (info.description.empty() ? "MCP 工具 " + info.name : info.description) +
                    "（来自 MCP 服务端 " + cfg.name + "）";
                t.parameters = info.input_schema;
                const std::string remote_name = info.name;
                t.handler = [raw, remote_name](const nlohmann::json& args) -> std::string {
                    std::string call_err;
                    const std::string result = raw->callTool(remote_name, args, &call_err);
                    if (!call_err.empty()) {
                        return "MCP 调用失败：" + call_err +
                               "\n（检查服务端是否运行、参数是否符合 inputSchema）";
                    }
                    return result;
                };
                registry->add(std::move(t));
            }
        }
        clients_.push_back(std::move(client));  // 保持子进程存活
    }
    return statuses;
}

}  // namespace agent
