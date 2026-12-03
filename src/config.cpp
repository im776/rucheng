#include "agent/config.hpp"

#include "agent/approval.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "agent/http_client.hpp"
#include "agent/sandbox.hpp"
#include <vector>
#include <cctype>

namespace agent {
namespace {

std::string envString(const char* name, const std::string& fallback = "") {
    const char* v = std::getenv(name);
    return (v && *v) ? std::string(v) : fallback;
}

// 把连接参数读成 LlmConfig（支持环境变量占位）
void readProfile(const nlohmann::json& j, LlmConfig& cfg) {
    if (!j.is_object()) return;
    if (j.contains("base_url") && j["base_url"].is_string()) {
        cfg.base_url = expandEnv(j["base_url"].get<std::string>());
    }
    if (j.contains("url") && j["url"].is_string()) {
        cfg.base_url = expandEnv(j["url"].get<std::string>());
    }
    if (j.contains("api_key") && j["api_key"].is_string()) {
        const std::string raw = j["api_key"].get<std::string>();
        const std::string expanded = expandEnv(raw);
        cfg.api_key = expanded.empty() ? raw : expanded;  // 展开为空则保留原值
    }
    if (j.contains("model") && j["model"].is_string()) {
        cfg.model = j["model"].get<std::string>();
    }
    if (j.contains("path") && j["path"].is_string()) cfg.path = j["path"].get<std::string>();
    cfg.temperature = j.value("temperature", cfg.temperature);
    cfg.max_tokens = j.value("max_tokens", cfg.max_tokens);
    cfg.stream = j.value("stream", cfg.stream);
    cfg.max_retries = j.value("max_retries", cfg.max_retries);
    cfg.retry_base_ms = j.value("retry_base_ms", cfg.retry_base_ms);
    cfg.thinking = j.value("thinking", cfg.thinking);
    cfg.reasoning_effort = j.value("reasoning_effort", cfg.reasoning_effort);
    cfg.thinking = j.value("thinking", cfg.thinking);
    cfg.reasoning_effort = j.value("reasoning_effort", cfg.reasoning_effort);
    if (j.contains("extra_body") && j["extra_body"].is_object()) cfg.extra_body = j["extra_body"];
    if (j.contains("headers") && j["headers"].is_object()) {
        cfg.headers.clear();
        for (auto it = j["headers"].begin(); it != j["headers"].end(); ++it) {
            if (it.value().is_string()) {
                cfg.headers[it.key()] = expandEnv(it.value().get<std::string>());
            }
        }
    }
}

// 脱敏：只保留前 4 后 4
std::string maskKey(const std::string& key) {
    if (key.empty()) return "(未设置)";
    if (key.size() <= 10) return "***";
    return key.substr(0, 4) + "..." + key.substr(key.size() - 4);
}

void readLlm(const nlohmann::json& j, LlmConfig& cfg) {
    if (j.contains("api_key") && j["api_key"].is_string()) {
        const std::string raw = j["api_key"].get<std::string>();
        const std::string expanded = expandEnv(raw);
        cfg.api_key = expanded.empty() ? raw : expanded;
    }
    if (j.contains("base_url") && j["base_url"].is_string()) {
        cfg.base_url = expandEnv(j["base_url"].get<std::string>());
    }
    if (j.contains("url") && j["url"].is_string()) {
        cfg.base_url = expandEnv(j["url"].get<std::string>());
    }
    cfg.model = j.value("model", cfg.model);
    cfg.temperature = j.value("temperature", cfg.temperature);
    cfg.max_tokens = j.value("max_tokens", cfg.max_tokens);
    cfg.path = j.value("path", cfg.path);
    cfg.stream = j.value("stream", cfg.stream);
    cfg.max_retries = j.value("max_retries", cfg.max_retries);
    cfg.retry_base_ms = j.value("retry_base_ms", cfg.retry_base_ms);
    cfg.thinking = j.value("thinking", cfg.thinking);
    cfg.reasoning_effort = j.value("reasoning_effort", cfg.reasoning_effort);
    cfg.thinking = j.value("thinking", cfg.thinking);
    cfg.reasoning_effort = j.value("reasoning_effort", cfg.reasoning_effort);
    if (j.contains("extra_body") && j["extra_body"].is_object()) cfg.extra_body = j["extra_body"];
    if (j.contains("headers") && j["headers"].is_object()) {
        cfg.headers.clear();
        for (auto it = j["headers"].begin(); it != j["headers"].end(); ++it) {
            if (it.value().is_string()) {
                cfg.headers[it.key()] = expandEnv(it.value().get<std::string>());
            }
        }
    }
}

}  // namespace

bool applyJson(AgentOptions& opts, const nlohmann::json& j, std::string* err) {
    if (!j.is_object()) {
        if (err) *err = "配置必须是 JSON 对象";
        return false;
    }
    // 1) 先载入用户自定义的服务商档案
    if (j.contains("providers") && j["providers"].is_object()) {
        for (auto it = j["providers"].begin(); it != j["providers"].end(); ++it) {
            LlmConfig profile;
            readProfile(it.value(), profile);
            opts.providers[it.key()] = profile;
        }
    }
    // 2) 选中某个档案（默认用第一个）
    if (j.contains("provider") && j["provider"].is_string()) {
        const std::string want = j["provider"].get<std::string>();
        if (opts.providers.count(want)) {
            opts.llm = opts.providers[want];
            opts.active_provider = want;
        } else if (err) {
            *err = "配置里的 provider 不存在: " + want;
            return false;
        }
    } else if (!opts.providers.empty()) {
        opts.llm = opts.providers.begin()->second;
        opts.active_provider = opts.providers.begin()->first;
    }

    // 3) 顶层直写 + 嵌套 llm 两种写法都支持（覆盖上面的档案）
    readLlm(j, opts.llm);
    if (j.contains("llm") && j["llm"].is_object()) readLlm(j["llm"], opts.llm);

    opts.system_prompt = j.value("system_prompt", opts.system_prompt);
    if (j.contains("personas")) opts.personas = parsePersonas(j["personas"]);
    if (j.contains("persona") && j["persona"].is_string()) {
        opts.active_persona = j["persona"].get<std::string>();
    }

    // 当前人格存在时，用它的提示词作为系统提示词（与 Agent 构造保持一致）
    if (const Persona* p = findPersona(opts.personas, opts.active_persona);
        p != nullptr && !p->system_prompt.empty()) {
        opts.system_prompt = p->system_prompt;
    }
    if (j.contains("prompt") && j["prompt"].is_string()) {
        opts.system_prompt = j["prompt"].get<std::string>();
    }
    opts.max_tool_rounds = j.value("max_tool_rounds", opts.max_tool_rounds);
    opts.context_max_chars = j.value("context_max_chars", opts.context_max_chars);
    opts.context_keep_recent = j.value("context_keep_recent", opts.context_keep_recent);
    opts.workspace_root = j.value("workspace_root", opts.workspace_root);

    if (j.contains("search")) {
        const auto& s = j["search"];
        if (s.is_string()) {
            opts.search.provider = providerFromString(s.get<std::string>());
        } else if (s.is_object()) {
            opts.search = SearchConfig::fromJson(s);
        }
    }
    if (j.contains("shell")) {
        const auto& sh = j["shell"];
        if (sh.is_boolean()) {
            opts.enable_shell_tool = sh.get<bool>();
            opts.shell.enabled = opts.enable_shell_tool;
        } else if (sh.is_object()) {
            opts.shell = ShellConfig::fromJson(sh);
            opts.enable_shell_tool = opts.shell.enabled;
        }
    }
    if (j.contains("file_write")) {
        const auto& fw = j["file_write"];
        if (fw.is_boolean()) {
            opts.enable_write_tool = fw.get<bool>();
            opts.file_write.enabled = opts.enable_write_tool;
        } else if (fw.is_object()) {
            opts.file_write = FileWriteConfig::fromJson(fw);
            opts.enable_write_tool = opts.file_write.enabled;
        }
    }
    // 顶层 sandbox：字符串 / 布尔 / 对象三种写法都接受
    if (j.contains("sandbox")) {
        opts.shell.sandbox = SandboxConfig::fromJson(j["sandbox"]);
    }
    if (j.contains("permission") && j["permission"].is_string()) {
        opts.permission = permissionPresetFromString(j["permission"].get<std::string>());
        switch (opts.permission) {
            case PermissionPreset::ReadOnly:
                opts.enable_write_tool = false;
                opts.enable_shell_tool = false;
                opts.file_write.enabled = false;
                opts.shell.enabled = false;
                break;
            case PermissionPreset::Trusted:
                opts.shell.allow_high_without_approval = true;
                opts.file_write.allow_high_without_approval = true;
                break;
            case PermissionPreset::Standard:
                break;
        }
    }
    if (j.contains("skills")) {
        const auto& sk = j["skills"];
        if (sk.is_boolean()) {
            opts.enable_skills = sk.get<bool>();
        } else if (sk.is_object()) {
            opts.enable_skills = sk.value("enabled", opts.enable_skills);
            opts.skills_dir = sk.value("dir", opts.skills_dir);
        } else if (sk.is_string()) {
            opts.skills_dir = sk.get<std::string>();
            opts.enable_skills = true;
        }
    }
    if (j.contains("mcp")) {
        auto servers = McpRegistry::serversFromJson(j["mcp"]);
        for (auto& sv : servers) {
            for (auto& kv : sv.env) kv.second = expandEnv(kv.second);
            sv.command = expandEnv(sv.command);
        }
        opts.mcp_servers = std::move(servers);
        opts.enable_mcp = true;
    }
    if (j.contains("tools") && j["tools"].is_object()) {
        const auto& t = j["tools"];
        opts.enable_builtin_tools = t.value("builtin", opts.enable_builtin_tools);
        opts.enable_search_tool = t.value("search", opts.enable_search_tool);
        opts.enable_write_tool = t.value("write", opts.enable_write_tool);
        opts.enable_shell_tool = t.value("shell", opts.enable_shell_tool);
        opts.enable_plan_tool = t.value("plan", opts.enable_plan_tool);
        opts.enable_mcp = t.value("mcp", opts.enable_mcp);
        opts.file_write.enabled = opts.enable_write_tool;
        opts.shell.enabled = opts.enable_shell_tool;
    }
    return true;
}

bool loadConfigFile(AgentOptions& opts, const std::string& path, std::string* err) {
    std::ifstream in(path);
    if (!in) return false;
    nlohmann::json j = nlohmann::json::parse(in, nullptr, false);
    if (j.is_discarded()) {
        if (err) *err = "配置文件不是合法 JSON: " + path;
        return false;
    }
    return applyJson(opts, j, err);
}

void applyEnv(AgentOptions& opts) {
    if (opts.llm.api_key.empty()) {
        std::string k = envString("RUCHENG_API_KEY");
        if (k.empty()) k = envString("MY_AGENT_API_KEY");
        if (!k.empty()) opts.llm.api_key = k;
    }
    if (opts.llm.api_key.empty()) opts.llm.api_key = envString("DEEPSEEK_API_KEY");
    if (opts.llm.api_key.empty()) opts.llm.api_key = envString("OPENAI_API_KEY");

    if (const auto v = envString("RUCHENG_BASE_URL"); !v.empty()) opts.llm.base_url = v;
    else if (const auto v2 = envString("MY_AGENT_BASE_URL"); !v2.empty()) opts.llm.base_url = v2;
    if (const auto v = envString("RUCHENG_MODEL"); !v.empty()) opts.llm.model = v;
    else if (const auto v2 = envString("MY_AGENT_MODEL"); !v2.empty()) opts.llm.model = v2;
    if (const auto v = envString("RUCHENG_SYSTEM_PROMPT"); !v.empty()) opts.system_prompt = v;
    else if (const auto v2 = envString("MY_AGENT_SYSTEM_PROMPT"); !v2.empty()) opts.system_prompt = v2;

    if (const auto v = envString("RUCHENG_SEARCH_PROVIDER"); !v.empty()) {
        opts.search.provider = providerFromString(v);
    } else if (const auto v2 = envString("MY_AGENT_SEARCH_PROVIDER"); !v2.empty()) {
        opts.search.provider = providerFromString(v2);
    }
    if (const auto v = envString("TAVILY_API_KEY"); !v.empty() && opts.search.api_key.empty()) {
        opts.search.api_key = v;
        if (opts.search.provider == SearchProvider::Bing) {
            opts.search.provider = SearchProvider::Tavily;
        }
    }
    if (const auto v = envString("SEARX_URL"); !v.empty()) {
        opts.search.endpoint = v;
        if (opts.search.provider == SearchProvider::Bing) {
            opts.search.provider = SearchProvider::Searx;
        }
    }
}

void validateOptions(AgentOptions& opts, std::vector<std::string>* warnings) {
    auto warn = [warnings](const std::string& msg) {
        if (warnings) warnings->push_back(msg);
    };
    auto clampInt = [&warn](int& v, int lo, int hi, const char* name) {
        if (v < lo) {
            warn(std::string(name) + "=" + std::to_string(v) + " 过小，已修正为 " +
                 std::to_string(lo));
            v = lo;
        } else if (v > hi) {
            warn(std::string(name) + "=" + std::to_string(v) + " 过大，已修正为 " +
                 std::to_string(hi));
            v = hi;
        }
    };

    clampInt(opts.max_tool_rounds, 1, 50, "max_tool_rounds");
    clampInt(opts.llm.max_tokens, 64, 200000, "max_tokens");
    clampInt(opts.llm.max_retries, 0, 10, "max_retries");
    clampInt(opts.llm.retry_base_ms, 0, 60000, "retry_base_ms");
    clampInt(opts.shell.timeout_sec, 1, 3600, "shell.timeout_sec");
    clampInt(opts.search.timeout_sec, 1, 300, "search.timeout_sec");
    clampInt(opts.search.max_results, 1, 20, "search.max_results");

    if (opts.llm.temperature < 0.0 || opts.llm.temperature > 2.0) {
        warn("temperature=" + std::to_string(opts.llm.temperature) + " 超出 [0,2]，已修正");
        opts.llm.temperature = std::clamp(opts.llm.temperature, 0.0, 2.0);
    }
    if (opts.shell.max_output_bytes < 1024) {
        warn("shell.max_output_bytes 过小，已修正为 1024");
        opts.shell.max_output_bytes = 1024;
    }
    if (opts.file_write.max_content_bytes < 1024) {
        warn("file_write.max_content_bytes 过小，已修正为 1024");
        opts.file_write.max_content_bytes = 1024;
    }
    if (opts.llm.base_url.empty()) {
        warn("base_url 为空，已回退到 https://api.deepseek.com");
        opts.llm.base_url = "https://api.deepseek.com";
    }
    if (opts.llm.model.empty()) {
        warn("model 为空，已回退到 deepseek-flash");
        opts.llm.model = "deepseek-flash";
    }
}

std::string expandEnv(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size();) {
        if (raw[i] != '$') {
            out += raw[i++];
            continue;
        }
        // ${VAR}
        if (i + 1 < raw.size() && raw[i + 1] == '{') {
            const size_t end = raw.find('}', i + 2);
            if (end != std::string::npos) {
                const std::string name = raw.substr(i + 2, end - i - 2);
                const char* v = std::getenv(name.c_str());
                if (v) out += v;
                i = end + 1;
                continue;
            }
        }
        // $VAR
        size_t j = i + 1;
        while (j < raw.size() &&
               (std::isalnum(static_cast<unsigned char>(raw[j])) || raw[j] == '_')) {
            ++j;
        }
        if (j > i + 1) {
            const std::string name = raw.substr(i + 1, j - i - 1);
            const char* v = std::getenv(name.c_str());
            if (v) out += v;
            i = j;
            continue;
        }
        out += raw[i++];
    }
    return out;
}

std::vector<std::string> providerNames(const AgentOptions& opts) {
    std::vector<std::string> names;
    names.reserve(opts.providers.size());
    for (const auto& kv : opts.providers) names.push_back(kv.first);
    return names;
}

bool useProvider(AgentOptions& opts, const std::string& name) {
    const auto it = opts.providers.find(name);
    if (it == opts.providers.end()) return false;
    opts.llm = it->second;
    opts.active_provider = name;
    return true;
}

bool testProviderApi(const AgentOptions& opts, std::string* info) {
    std::string base = opts.llm.base_url;
    while (!base.empty() && base.back() == '/') base.pop_back();
    // 由 /chat/completions 推出 /models
    std::string url = base + "/models";

    HttpClient http;
    std::vector<std::string> headers = {"Accept: application/json"};
    if (!opts.llm.api_key.empty()) headers.push_back("Authorization: Bearer " + opts.llm.api_key);
    for (const auto& kv : opts.llm.headers) headers.push_back(kv.first + ": " + kv.second);

    const auto res = http.get(url, headers, 20);
    if (!res.error.empty()) {
        if (info) *info = "连接失败: " + res.error + " (" + url + ")";
        return false;
    }
    if (res.status == 200) {
        if (info) *info = "可用 ✓ GET " + url + " -> 200";
        return true;
    }
    if (info) {
        *info = "不可用 ✗ GET " + url + " -> HTTP " + std::to_string(res.status) + "：" +
                truncateUtf8(res.body, 200);
    }
    return false;
}

nlohmann::json toJson(const AgentOptions& opts) {
    nlohmann::json providers = nlohmann::json::object();
    for (const auto& kv : opts.providers) {
        providers[kv.first] = {{"base_url", kv.second.base_url},
                               {"model", kv.second.model},
                               {"path", kv.second.path},
                               {"api_key", maskKey(kv.second.api_key)},
                               {"headers", nlohmann::json::object()}};
        for (const auto& h : kv.second.headers) providers[kv.first]["headers"][h.first] = "***";
    }
    return {{"provider", opts.active_provider},
            {"providers", providers},
            {"base_url", opts.llm.base_url},
            {"api_key", maskKey(opts.llm.api_key)},
            {"model", opts.llm.model},
            {"path", opts.llm.path},
            {"temperature", opts.llm.temperature},
            {"max_tokens", opts.llm.max_tokens},
            {"system_prompt", opts.system_prompt},
            {"persona", opts.active_persona},
            {"personas", [&opts] {
                 nlohmann::json arr = nlohmann::json::array();
                 for (const auto& p : opts.personas) arr.push_back(p.toJson());
                 return arr;
             }()},
            {"max_tool_rounds", opts.max_tool_rounds},
            {"context_max_chars", opts.context_max_chars},
            {"context_keep_recent", opts.context_keep_recent},
            {"workspace_root", opts.workspace_root},
            {"tools", {{"builtin", opts.enable_builtin_tools},
                       {"search", opts.enable_search_tool},
                       {"plan", opts.enable_plan_tool},
                       {"mcp", opts.enable_mcp},
                       {"skills", opts.enable_skills},
                       {"write", opts.enable_write_tool},
                       {"shell", opts.enable_shell_tool}}},
            {"shell", opts.shell.toJson()},
            {"file_write", opts.file_write.toJson()},
            {"search", opts.search.toJson()},
            {"extra_body", opts.llm.extra_body}};
}

std::string describe(const AgentOptions& opts) {
    std::ostringstream os;
    os << "  服务商   : " << (opts.active_provider.empty() ? "(直接配置)" : opts.active_provider)
       << "  可选: ";
    const auto names = providerNames(opts);
    if (names.empty()) {
        os << "(未定义，可在 config.json 的 providers 里加)";
    } else {
        for (size_t i = 0; i < names.size(); ++i) os << (i ? ", " : "") << names[i];
    }
    os << "\n";
    os << "  接口地址 : " << opts.llm.base_url << opts.llm.path << "\n"
       << "  模型     : " << opts.llm.model << "\n"
       << "  API key  : " << maskKey(opts.llm.api_key) << "\n"
       << "  温度/上限: " << opts.llm.temperature << " / " << opts.llm.max_tokens
       << (opts.llm.stream ? "  流式: 开" : "  流式: 关") << "\n"
       << "  上下文   : 超过 " << opts.context_max_chars << " 字符裁剪，保留最近 "
       << opts.context_keep_recent << " 条\n"
       << "  搜索源   : " << toString(opts.search.provider);
    if (opts.search.provider == SearchProvider::Searx ||
        opts.search.provider == SearchProvider::Custom) {
        os << " (" << opts.search.endpoint << ")";
    }
    os << " 条数上限 " << opts.search.max_results << "\n"
       << "  人格     : " << (opts.active_persona.empty() ? std::string("默认") : opts.active_persona)
       << "（共 " << opts.personas.size() << " 个）\n"
       << "  提示词   : " << (opts.system_prompt.size() > 90
                                  ? truncateUtf8(opts.system_prompt, 90) + "…"
                                  : opts.system_prompt)
       << "\n"
       << "  工具     : " << (opts.enable_builtin_tools ? "内置" : "-")
       << " / " << (opts.enable_search_tool ? "web_search" : "-")
       << " / " << (opts.enable_write_tool ? "write_file" : "-")
       << " / " << (opts.enable_shell_tool ? "run_command" : "-")
       << " / " << (opts.enable_plan_tool ? "update_plan" : "-")
       << " / MCP " << (opts.enable_mcp ? std::to_string(opts.mcp_servers.size()) + " 个服务端" : "关闭")
       << " / 技能 " << (opts.enable_skills ? opts.skills_dir : std::string("关闭")) << "\n"
       << "  权限预设 : " << toString(opts.permission) << "（"
       << (opts.permission == PermissionPreset::ReadOnly
               ? "仅只读工具"
               : opts.permission == PermissionPreset::Trusted ? "高权限免认证，危险！"
                                                             : "写/执行需自确认，隐藏文件需认证")
       << "）\n"
       << "  沙箱     : " << toString(opts.shell.sandbox.mode) << "（";
    {
        const SandboxStatus st = probeSandbox();
        if (opts.shell.sandbox.mode == SandboxMode::Off) {
            os << "已关闭，命令与主进程同权限";
        } else if (!st.supported) {
            os << st.reason
               << (opts.shell.sandbox.mode == SandboxMode::Strict ? "，将拒绝执行命令" : "，照常执行");
        } else {
            os << st.reason << "，写限工作目录/临时目录，联网"
               << (opts.shell.sandbox.allow_network ? "允许" : "禁止");
        }
    }
    os << "）\n";
    return os.str();
}

bool savePersonas(const std::string& config_path, const std::vector<Persona>& personas,
                  const std::string& active, std::string* err) {
    if (config_path.empty()) {
        if (err) *err = "没有配置文件路径";
        return false;
    }
    nlohmann::json j = nlohmann::json::object();
    {
        std::ifstream in(config_path);
        if (in) {
            try {
                in >> j;
            } catch (const std::exception&) {
                if (err) *err = "现有配置文件不是合法 JSON，已放弃写入（避免覆盖）";
                return false;
            }
            if (!j.is_object()) j = nlohmann::json::object();
        }
    }
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& p : personas) arr.push_back(p.toJson());
    j["personas"] = arr;
    j["persona"] = active;

    std::ofstream out(config_path, std::ios::trunc);
    if (!out) {
        if (err) *err = "无法写入 " + config_path;
        return false;
    }
    out << j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) << "\n";
    if (!out) {
        if (err) *err = "写入 " + config_path + " 失败";
        return false;
    }
    return true;
}

}  // namespace agent
