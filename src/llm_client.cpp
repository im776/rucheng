#include "agent/llm_client.hpp"

#include "agent/approval.hpp"

#include <chrono>
#include <thread>
#include <utility>
#include <vector>
#include <algorithm>

namespace agent {
namespace {

std::string joinUrl(std::string base, const std::string& path) {
    while (!base.empty() && base.back() == '/') base.pop_back();
    if (path.empty()) return base;
    if (path.front() == '/') return base + path;
    return base + "/" + path;
}

bool retryableStatus(long status) {
    return status == 408 || status == 409 || status == 429 || status == 500 || status == 502 ||
           status == 503 || status == 504;
}

void sleepBackoff(int attempt, int base_ms) {
    int ms = base_ms;
    for (int i = 0; i < attempt; ++i) ms *= 2;
    if (ms > 8000) ms = 8000;
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

std::vector<std::string> authHeaders(const LlmConfig& cfg, bool stream) {
    std::vector<std::string> headers = {"Authorization: Bearer " + cfg.api_key,
                                        "Accept: application/json"};
    if (stream) headers.push_back("Accept: text/event-stream");
    for (const auto& kv : cfg.headers) headers.push_back(kv.first + ": " + kv.second);
    return headers;
}

nlohmann::json buildBody(const LlmConfig& cfg, const nlohmann::json& messages,
                         const nlohmann::json& tools, bool stream) {
    nlohmann::json body = {{"model", cfg.model},
                           {"messages", messages},
                           {"temperature", cfg.temperature},
                           {"max_tokens", cfg.max_tokens},
                           {"stream", stream}};
    if (stream) body["stream_options"] = {{"include_usage", true}};
    if (cfg.thinking == "enabled" || cfg.thinking == "disabled") {
        body["thinking"] = {{"type", cfg.thinking}};
    }
    if (!cfg.reasoning_effort.empty()) body["reasoning_effort"] = cfg.reasoning_effort;
    if (tools.is_array() && !tools.empty()) {
        body["tools"] = tools;
        body["tool_choice"] = "auto";
    }
    if (cfg.extra_body.is_object()) {
        for (auto it = cfg.extra_body.begin(); it != cfg.extra_body.end(); ++it) {
            body[it.key()] = it.value();
        }
    }
    return body;
}

// 解析非流式响应
ChatResult parseFull(const std::string& body_text) {
    ChatResult out;
    out.raw = nlohmann::json::parse(body_text, nullptr, false);
    if (out.raw.is_discarded()) {
        out.error = "响应不是合法 JSON: " + truncateUtf8(body_text, 200);
        return out;
    }
    if (!out.raw.contains("choices") || !out.raw["choices"].is_array() ||
        out.raw["choices"].empty()) {
        out.error = "响应缺少 choices 字段: " + truncateUtf8(body_text, 200);
        return out;
    }
    const auto& msg = out.raw["choices"][0]["message"];
    if (msg.contains("content") && msg["content"].is_string()) {
        out.content = msg["content"].get<std::string>();
    }
    if (msg.contains("reasoning_content") && msg["reasoning_content"].is_string()) {
        out.reasoning = msg["reasoning_content"].get<std::string>();
    }
    if (msg.contains("tool_calls") && msg["tool_calls"].is_array()) {
        out.tool_calls = msg["tool_calls"];
    }
    if (out.raw.contains("usage")) {
        out.prompt_tokens = out.raw["usage"].value("prompt_tokens", 0);
        out.completion_tokens = out.raw["usage"].value("completion_tokens", 0);
    }
    out.ok = true;
    return out;
}

}  // namespace

LlmClient::LlmClient(LlmConfig cfg) : cfg_(std::move(cfg)) {
    while (!cfg_.base_url.empty() && cfg_.base_url.back() == '/') cfg_.base_url.pop_back();
}

void LlmClient::setConfig(LlmConfig cfg) {
    while (!cfg.base_url.empty() && cfg.base_url.back() == '/') cfg.base_url.pop_back();
    cfg_ = std::move(cfg);
}

ChatResult LlmClient::chat(const nlohmann::json& messages, const nlohmann::json& tools) {
    ChatResult out;
    if (cfg_.api_key.empty()) {
        out.error = "缺少 API key";
        return out;
    }

    const std::string url = joinUrl(cfg_.base_url, cfg_.path);
    const std::string payload = buildBody(cfg_, messages, tools, false).dump();
    const int attempts = std::max(1, cfg_.max_retries + 1);

    for (int i = 0; i < attempts; ++i) {
        const auto res = http_.postJson(url, payload, authHeaders(cfg_, false));
        if (!res.error.empty()) {
            out.error = "网络错误: " + res.error + " (" + url + ")";
            if (i + 1 < attempts) { sleepBackoff(i, cfg_.retry_base_ms); continue; }
            return out;
        }
        if (!res.ok()) {
            out.error = "HTTP " + std::to_string(res.status) + ": " + truncateUtf8(res.body, 400);
            if (retryableStatus(res.status) && i + 1 < attempts) {
                sleepBackoff(i, cfg_.retry_base_ms);
                continue;
            }
            return out;
        }
        return parseFull(res.body);
    }
    out.error = "重试 " + std::to_string(cfg_.max_retries) + " 次后仍失败";
    return out;
}

ChatResult LlmClient::chatStream(const nlohmann::json& messages, const nlohmann::json& tools,
                                 const TextDeltaFn& onDelta, const TextDeltaFn& onReasoning,
                                 const ToolDeltaFn& onToolDelta) {
    ChatResult out;
    if (cfg_.api_key.empty()) {
        out.error = "缺少 API key";
        return out;
    }

    const std::string url = joinUrl(cfg_.base_url, cfg_.path);
    const std::string payload = buildBody(cfg_, messages, tools, true).dump();
    const int attempts = std::max(1, cfg_.max_retries + 1);

    for (int attempt = 0; attempt < attempts; ++attempt) {
        std::string buffer;         // SSE 行缓冲
        std::string collected;      // 累积的完整文本
        std::string reasoning;      // 累积的思维链
        nlohmann::json toolCalls = nlohmann::json::array();
        bool sawDone = false;
        bool parseError = false;
        std::string parseErrorText;
        int promptTokens = 0, completionTokens = 0;

        std::vector<int> pending_tool_deltas;

        auto handleEvent = [&](const std::string& data) {
            if (data.empty() || data == "[DONE]") {
                if (data == "[DONE]") sawDone = true;
                return;
            }
            const auto j = nlohmann::json::parse(data, nullptr, false);
            if (j.is_discarded()) {
                parseError = true;
                parseErrorText = "SSE 片段不是合法 JSON: " + truncateUtf8(data, 120);
                return;
            }
            if (j.contains("usage") && j["usage"].is_object()) {
                promptTokens = j["usage"].value("prompt_tokens", promptTokens);
                completionTokens = j["usage"].value("completion_tokens", completionTokens);
            }
            if (!j.contains("choices") || !j["choices"].is_array() || j["choices"].empty()) return;
            const auto& choice = j["choices"][0];
            if (!choice.contains("delta")) return;
            const auto& delta = choice["delta"];

            if (delta.contains("reasoning_content") && delta["reasoning_content"].is_string()) {
                const std::string piece = delta["reasoning_content"].get<std::string>();
                if (!piece.empty()) {
                    reasoning += piece;
                    if (onReasoning) onReasoning(piece);
                }
            }
            if (delta.contains("content") && delta["content"].is_string()) {
                const std::string piece = delta["content"].get<std::string>();
                if (!piece.empty()) {
                    collected += piece;
                    if (onDelta) onDelta(piece);
                }
            }
            if (delta.contains("tool_calls") && delta["tool_calls"].is_array()) {
                for (const auto& tc : delta["tool_calls"]) {
                    const int index = tc.value("index", 0);
                    while (static_cast<int>(toolCalls.size()) <= index) {
                        toolCalls.push_back({{"id", ""},
                                             {"type", "function"},
                                             {"function", {{"name", ""}, {"arguments", ""}}}});
                    }
                    auto& slot = toolCalls[index];
                    if (tc.contains("id") && tc["id"].is_string() && !tc["id"].get<std::string>().empty()) {
                        slot["id"] = tc["id"];
                    }
                    if (tc.contains("function") && tc["function"].is_object()) {
                        const auto& fn = tc["function"];
                        // 记录本次增量，稍后统一回调（此时 arguments 已拼接）
                        pending_tool_deltas.push_back(index);
                        if (fn.contains("name") && fn["name"].is_string()) {
                            const std::string n = fn["name"].get<std::string>();
                            if (!n.empty()) slot["function"]["name"] = n;
                        }
                        if (fn.contains("arguments") && fn["arguments"].is_string()) {
                            slot["function"]["arguments"] =
                                slot["function"]["arguments"].get<std::string>() +
                                fn["arguments"].get<std::string>();
                        }
                    }
                }
            }
        };

        auto flushToolDeltas = [&]() {
            if (onToolDelta == nullptr || pending_tool_deltas.empty()) {
                pending_tool_deltas.clear();
                return;
            }
            for (int idx : pending_tool_deltas) {
                if (idx < 0 || static_cast<size_t>(idx) >= toolCalls.size()) continue;
                const auto& slot = toolCalls[idx];
                onToolDelta(idx, slot["function"].value("name", std::string()),
                            slot["function"].value("arguments", std::string()));
            }
            pending_tool_deltas.clear();
        };

        auto onChunk = [&](const char* data, std::size_t len) -> bool {
            buffer.append(data, len);
            size_t pos;
            while ((pos = buffer.find('\n')) != std::string::npos) {
                std::string line = buffer.substr(0, pos);
                buffer.erase(0, pos + 1);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.rfind("data:", 0) == 0) {
                    std::string payloadLine = line.substr(5);
                    if (!payloadLine.empty() && payloadLine.front() == ' ') payloadLine.erase(0, 1);
                    handleEvent(payloadLine);
                    flushToolDeltas();
                }
            }
            return true;
        };

        const auto res = http_.postStream(url, payload, authHeaders(cfg_, true), onChunk, 300);

        if (!res.error.empty()) {
            out.error = "网络错误: " + res.error + " (" + url + ")";
            if (attempt + 1 < attempts) { sleepBackoff(attempt, cfg_.retry_base_ms); continue; }
            return out;
        }
        if (!res.ok()) {
            out.error = "HTTP " + std::to_string(res.status) + ": " + truncateUtf8(res.body, 400);
            if (retryableStatus(res.status) && attempt + 1 < attempts) {
                sleepBackoff(attempt, cfg_.retry_base_ms);
                continue;
            }
            return out;
        }
        if (parseError) {
            out.error = parseErrorText;
            return out;
        }
        // 有些网关忽略 stream=true 直接返回整包 JSON
        if (!sawDone && collected.empty() && reasoning.empty() && toolCalls.empty() && !res.body.empty() &&
            res.body.front() == '{') {
            return parseFull(res.body);
        }

        out.content = collected;
        out.reasoning = reasoning;
        out.tool_calls = toolCalls;
        out.prompt_tokens = promptTokens;
        out.completion_tokens = completionTokens;
        out.ok = true;
        return out;
    }

    out.error = "重试 " + std::to_string(cfg_.max_retries) + " 次后仍失败";
    return out;
}

}  // namespace agent
