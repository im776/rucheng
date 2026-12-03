#pragma once
#include <functional>
#include <map>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent/http_client.hpp"

namespace agent {

// 任意 OpenAI 兼容后端的连接参数（DeepSeek / OpenAI / 本地 vLLM / Ollama / 自建网关）
struct LlmConfig {
    std::string base_url = "https://api.deepseek.com";
    std::string api_key;
    std::string model = "deepseek-flash";
    double temperature = 0.3;
    int max_tokens = 2048;
    std::string path = "/chat/completions";  // 部分网关路径不同，可改
    // 自定义请求头：不同网关可能需要 X-Api-Key / X-Org 之类
    std::map<std::string, std::string> headers;
    nlohmann::json extra_body = nlohmann::json::object();  // 透传给 API 的额外字段
    bool stream = true;        // 是否用流式输出（逐字返回）
    std::string thinking = "auto";        // auto / enabled / disabled（思考模式）
    std::string reasoning_effort;         // 空=不指定；low / high / max
    int max_retries = 3;       // 网络/5xx 重试次数
    int retry_base_ms = 800;   // 退避基数（指数增长）
};

struct ChatResult {
    bool ok = false;
    std::string content;
    std::string reasoning;   // 思维链（reasoning_content），带 tools 的请求必须回传
    nlohmann::json tool_calls = nlohmann::json::array();
    std::string error;
    nlohmann::json raw;
    int prompt_tokens = 0;
    int completion_tokens = 0;
};

class LlmClient {
public:
    explicit LlmClient(LlmConfig cfg);

    ChatResult chat(const nlohmann::json& messages, const nlohmann::json& tools);

    // 流式：正文与思维链分别通过 onDelta / onReasoning 实时回调
    using TextDeltaFn = std::function<void(const std::string&)>;
    // 工具调用增量：index 为调用序号，name 为工具名（可能后到），argsSoFar 为累计参数
    using ToolDeltaFn = std::function<void(int index, const std::string& name,
                                           const std::string& argsSoFar)>;
    ChatResult chatStream(const nlohmann::json& messages, const nlohmann::json& tools,
                          const TextDeltaFn& onDelta,
                          const TextDeltaFn& onReasoning = nullptr,
                          const ToolDeltaFn& onToolDelta = nullptr);

    const LlmConfig& config() const { return cfg_; }
    LlmConfig& mutableConfig() { return cfg_; }
    void setConfig(LlmConfig cfg);  // 运行期切换服务商

private:
    LlmConfig cfg_;
    HttpClient http_;
};

}  // namespace agent
