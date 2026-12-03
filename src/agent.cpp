#include "agent/agent.hpp"

#include <filesystem>

#include "agent/vision.hpp"

#include <iostream>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace agent {

namespace fs = std::filesystem;

std::string toString(PermissionPreset p) {
    switch (p) {
        case PermissionPreset::ReadOnly: return "readonly";
        case PermissionPreset::Trusted: return "trusted";
        case PermissionPreset::Standard: break;
    }
    return "standard";
}

PermissionPreset permissionPresetFromString(const std::string& s) {
    if (s == "readonly" || s == "read-only" || s == "read") return PermissionPreset::ReadOnly;
    if (s == "trusted" || s == "full" || s == "allow-high") return PermissionPreset::Trusted;
    return PermissionPreset::Standard;
}

namespace {

// 判断一批工具调用是否都是只读操作（只读才允许并行，写/执行/联网保持顺序，避免冲突）
bool batchIsReadOnly(const nlohmann::json& tool_calls) {
    for (const auto& call : tool_calls) {
        const std::string name = call["function"].value("name", "");
        if (name == "read_file" || name == "list_dir" || name == "get_current_time" ||
            name == "web_search") {
            continue;
        }
        if (name == "run_command") {
            const std::string args_text = call["function"].value("arguments", "{}");
            const auto args = nlohmann::json::parse(args_text, nullptr, false);
            if (args.is_discarded()) return false;
            if (args.contains("commands") && args["commands"].is_array()) {
                for (const auto& c : args["commands"]) {
                    if (!c.is_string()) return false;
                    if (classifyCommand(c.get<std::string>()).level != Privilege::Low) return false;
                }
                continue;
            }
            const std::string cmd = args.value("command", "");
            if (cmd.empty()) return false;
            if (classifyCommand(cmd).level != Privilege::Low) return false;
            continue;
        }
        return false;  // write_file 等写操作保持串行
    }
    return true;
}

}  // namespace

Agent::Agent(AgentOptions opts) : opts_(std::move(opts)), llm_(opts_.llm) {
    // 工作目录规范成绝对路径：沙箱可写清单、审计日志、界面展示都用同一份
    {
        std::error_code ec;
        const fs::path abs = fs::absolute(opts_.workspace_root, ec);
        if (!ec && !abs.empty()) opts_.workspace_root = abs.lexically_normal().string();
    }
    // 配置里没写 personas 时，把当前 system_prompt 当作一个人格「builtin」——
    // 它和别的人格完全等价：可改名、可改提示词、可切换、有其它人格时可删除。
    // 名字优先用配置里的 persona，这样只写 "persona": "老王" 也能生效。
    if (opts_.personas.empty()) {
        Persona builtin;
        builtin.name = opts_.active_persona.empty() ? std::string(kDefaultPersonaName)
                                                    : opts_.active_persona;
        builtin.description = "工程搭档";
        builtin.system_prompt = opts_.system_prompt;
        opts_.personas.push_back(std::move(builtin));
        opts_.active_persona = opts_.personas.front().name;
    }
    if (opts_.active_persona.empty() ||
        findPersona(opts_.personas, opts_.active_persona) == nullptr) {
        opts_.active_persona = opts_.personas.front().name;
    }
    if (const Persona* p = findPersona(opts_.personas, opts_.active_persona);
        p != nullptr && !p->system_prompt.empty()) {
        opts_.system_prompt = p->system_prompt;
    }

    // 先扫技能，rebuildTools 里要按清单注册 use_skill
    if (opts_.enable_skills) skills_.scan(opts_.skills_dir);
    rebuildTools();
    // MCP 服务端只能启动一次（避免每次重建工具都重启子进程）
    if (opts_.enable_mcp && !opts_.mcp_servers.empty()) {
        mcp_status_ = mcp_.attach(opts_.mcp_servers, &tools_);
    }
    reset();
}

void Agent::rebuildTools() {
    if (opts_.enable_builtin_tools) {
        tools_ = ToolRegistry::makeBuiltin(opts_.workspace_root);
    } else {
        tools_.setWorkspaceRoot(opts_.workspace_root);
    }
    if (opts_.enable_write_tool && opts_.file_write.enabled) {
        FileWriteConfig fw = opts_.file_write;
        if (fw.workspace_root.empty() || fw.workspace_root == ".") {
            fw.workspace_root = opts_.workspace_root;
        }
        tools_.add(makeWriteFileTool(fw));
        tools_.add(makeEditFileTool(fw));
    }
    if (opts_.enable_shell_tool && opts_.shell.enabled) {
        ShellConfig sc = opts_.shell;
        if (sc.workspace_root.empty() || sc.workspace_root == ".") {
            sc.workspace_root = opts_.workspace_root;
        }
        tools_.add(makeShellTool(sc));
    }
    if (opts_.enable_plan_tool) {
        tools_.add(makePlanTool(&plan_));
    }
    if (opts_.enable_skills && !skills_.empty()) {
        tools_.add(skills_.makeUseSkillTool());
    }
    if (opts_.enable_search_tool && opts_.search.provider != SearchProvider::None) {
        tools_.add(makeWebSearchTool(opts_.search));
    }
}

void Agent::reset() {
    messages_ = nlohmann::json::array();
    std::string sys = opts_.system_prompt;
    const std::string skills_summary = skills_.summary();
    if (!skills_summary.empty()) sys += "\n" + skills_summary;
    messages_.push_back({{"role", "system"}, {"content", sys}});
}

void Agent::rebuildSystemMessage() {
    if (!messages_.empty() && messages_[0]["role"] == "system") {
        std::string sys = opts_.system_prompt;
        const std::string skills_summary = skills_.summary();
        if (!skills_summary.empty()) sys += "\n" + skills_summary;
        messages_[0]["content"] = sys;
    }
}

void Agent::setModel(const std::string& model) {
    opts_.llm.model = model;
    llm_.mutableConfig().model = model;
}

void Agent::setBaseUrl(const std::string& base_url) {
    std::string v = base_url;
    while (!v.empty() && v.back() == '/') v.pop_back();
    opts_.llm.base_url = v;
    llm_.mutableConfig().base_url = v;
}

void Agent::setApiKey(const std::string& api_key) {
    opts_.llm.api_key = api_key;
    llm_.mutableConfig().api_key = api_key;
}

void Agent::setSystemPrompt(const std::string& prompt) {
    opts_.system_prompt = prompt;
    rebuildSystemMessage();
}

bool Agent::setPersona(const std::string& name, std::string* error) {
    const Persona* p = findPersona(opts_.personas, name);
    if (p == nullptr) {
        if (error) *error = "没有叫「" + name + "」的人格";
        return false;
    }
    opts_.active_persona = p->name;
    opts_.system_prompt = p->system_prompt;
    rebuildSystemMessage();
    return true;
}

bool Agent::upsertPersona(const Persona& p, std::string* error) {
    if (p.name.empty()) {
        if (error) *error = "人格名不能为空";
        return false;
    }
    if (!agent::upsertPersona(opts_.personas, p)) {
        if (error) *error = "写入人格失败";
        return false;
    }
    // 改的是当前人格，就立即生效
    if (opts_.active_persona == p.name) {
        opts_.system_prompt = p.system_prompt;
        rebuildSystemMessage();
    }
    return true;
}

bool Agent::deletePersona(const std::string& name, std::string* error) {
    if (opts_.personas.size() <= 1) {
        if (error) *error = "至少要保留一个人格";
        return false;
    }
    if (findPersona(opts_.personas, name) == nullptr) {
        if (error) *error = "没有叫「" + name + "」的人格";
        return false;
    }
    const bool was_active = (opts_.active_persona == name);
    agent::removePersona(opts_.personas, name);
    if (was_active) {
        opts_.active_persona = opts_.personas.front().name;
        opts_.system_prompt = opts_.personas.front().system_prompt;
        rebuildSystemMessage();
    }
    return true;
}

void Agent::setSampling(double temperature, int max_tokens) {
    opts_.llm.temperature = temperature;
    opts_.llm.max_tokens = max_tokens;
    llm_.mutableConfig().temperature = temperature;
    llm_.mutableConfig().max_tokens = max_tokens;
}

void Agent::setSandbox(const SandboxConfig& cfg) {
    opts_.shell.sandbox = cfg;
    rebuildTools();
}

void Agent::setPermissionPreset(PermissionPreset preset) {
    opts_.permission = preset;
    switch (preset) {
        case PermissionPreset::ReadOnly:
            opts_.enable_write_tool = false;
            opts_.enable_shell_tool = false;
            opts_.file_write.enabled = false;
            opts_.shell.enabled = false;
            opts_.shell.allow_high_without_approval = false;
            opts_.file_write.allow_high_without_approval = false;
            break;
        case PermissionPreset::Trusted:
            opts_.enable_write_tool = true;
            opts_.enable_shell_tool = true;
            opts_.file_write.enabled = true;
            opts_.shell.enabled = true;
            opts_.shell.allow_high_without_approval = true;
            opts_.file_write.allow_high_without_approval = true;
            break;
        case PermissionPreset::Standard:
        default:
            opts_.enable_write_tool = true;
            opts_.enable_shell_tool = true;
            opts_.file_write.enabled = true;
            opts_.shell.enabled = true;
            opts_.shell.allow_high_without_approval = false;
            opts_.file_write.allow_high_without_approval = false;
            break;
    }
    rebuildTools();
}

void Agent::setThinking(const std::string& mode, const std::string& effort) {
    opts_.llm.thinking = mode;
    opts_.llm.reasoning_effort = effort;
    llm_.mutableConfig().thinking = mode;
    llm_.mutableConfig().reasoning_effort = effort;
}

void Agent::setStreamEnabled(bool enabled) {
    opts_.llm.stream = enabled;
    llm_.mutableConfig().stream = enabled;
}

void Agent::setSearchConfig(const SearchConfig& cfg) {
    opts_.search = cfg;
    rebuildTools();  // 重建工具表，按新配置装配
}

bool Agent::useCustomEndpoint(const LlmConfig& cfg, const std::string& name) {
    if (cfg.base_url.empty()) return false;
    LlmConfig profile = cfg;
    while (!profile.base_url.empty() && profile.base_url.back() == '/') profile.base_url.pop_back();
    opts_.providers[name] = profile;
    opts_.llm = profile;
    opts_.active_provider = name;
    llm_.setConfig(profile);
    return true;
}

void Agent::useProvider(const std::string& name) { (void)useProviderChecked(name); }

bool Agent::useProviderChecked(const std::string& name) {
    const auto it = opts_.providers.find(name);
    if (it == opts_.providers.end()) return false;
    opts_.llm = it->second;
    opts_.active_provider = name;
    llm_.setConfig(opts_.llm);
    return true;
}

void Agent::addTool(Tool tool) { tools_.add(std::move(tool)); }

nlohmann::json Agent::exportSession() const {
    return {{"version", 2},
            {"provider", opts_.active_provider},
            {"model", opts_.llm.model},
            {"system_prompt", opts_.system_prompt},
            {"persona", opts_.active_persona},
            {"plan", plan_.toJson()},
            // 内联图片换成占位，避免会话文件被 base64 撑大
            {"messages", stripInlineImages(messages_)}};
}

bool Agent::importSession(const nlohmann::json& j) {
    if (!j.is_object() || !j.contains("messages") || !j["messages"].is_array() ||
        j["messages"].empty()) {
        return false;
    }
    const auto& msgs = j["messages"];
    if (!msgs[0].is_object() || msgs[0].value("role", "") != "system") return false;
    messages_ = msgs;
    if (j.contains("system_prompt") && j["system_prompt"].is_string()) {
        opts_.system_prompt = j["system_prompt"].get<std::string>();
    }
    if (j.contains("plan")) plan_.fromJson(j["plan"]);
    return true;
}

int Agent::trimContext() {
    const size_t kMaxChars = opts_.context_max_chars;
    const size_t kKeepRecent = opts_.context_keep_recent;
    if (kMaxChars == 0) return 0;  // 0 表示不裁剪
    if (messages_.size() <= kKeepRecent + 1) return 0;
    if (messages_.dump().size() <= kMaxChars) return 0;

    nlohmann::json kept = nlohmann::json::array();
    kept.push_back(messages_[0]);  // system
    size_t start = messages_.size() - kKeepRecent;
    // 不能以工具结果开头（会与前面的 assistant tool_calls 脱节）
    while (start < messages_.size() && messages_[start].value("role", "") == "tool") ++start;
    for (size_t i = start; i < messages_.size(); ++i) kept.push_back(messages_[i]);
    const int dropped = static_cast<int>(messages_.size() - kept.size());
    messages_ = std::move(kept);
    return dropped;
}

TurnResult Agent::runDetailed(const std::string& user_input,
                              const LlmClient::TextDeltaFn& onDelta,
                              const std::vector<std::string>& image_paths,
                              const LlmClient::TextDeltaFn& onReasoning,
                              const LlmClient::ToolDeltaFn& onToolDelta) {
    TurnResult out;
    if (image_paths.empty()) {
        messages_.push_back({{"role", "user"}, {"content", user_input}});
    } else {
        std::vector<std::string> errors;
        const auto content = buildUserContent(user_input, image_paths, &errors);
        for (const auto& e : errors) {
            std::lock_guard<std::mutex> lock(log_mutex_);
            std::cerr << "  [图片] " << e << std::endl;
        }
        messages_.push_back({{"role", "user"}, {"content", content}});
    }

    const nlohmann::json tools_schema =
        tools_.empty() ? nlohmann::json::array() : tools_.schemaForLlm();

    for (int round = 0; round < opts_.max_tool_rounds; ++round) {
        out.trimmed_messages += trimContext();
        const ChatResult res =
            llm_.config().stream
                ? llm_.chatStream(messages_, tools_schema, onDelta, onReasoning, onToolDelta)
                : llm_.chat(messages_, tools_schema);
        if (!res.reasoning.empty()) out.reasoning += res.reasoning;
        out.prompt_tokens += res.prompt_tokens;
        out.completion_tokens += res.completion_tokens;
        total_prompt_tokens_ += res.prompt_tokens;
        total_completion_tokens_ += res.completion_tokens;
        if (!res.ok) {
            out.ok = false;
            out.error = res.error;
            return out;
        }

        nlohmann::json assistant_msg = {{"role", "assistant"}, {"content", res.content}};
        // 携带 tools 的请求必须回传 reasoning_content，否则 API 会 400
        if (!res.reasoning.empty()) assistant_msg["reasoning_content"] = res.reasoning;
        if (!res.tool_calls.empty()) assistant_msg["tool_calls"] = res.tool_calls;
        messages_.push_back(assistant_msg);

        if (res.tool_calls.empty()) {
            out.ok = true;
            out.text = res.content;
            out.tool_rounds = round;
            return out;
        }

        ++out.tool_rounds;
        // 执行本轮所有工具调用；若全是只读操作则并行，缩短总耗时
        const size_t n = res.tool_calls.size();
        std::vector<nlohmann::json> toolMessages(n);

        auto runOne = [this, &res, n](size_t i) {
            const auto& call = res.tool_calls[i];
            const auto& fn = call["function"];
            const std::string name = fn.value("name", "");
            const std::string args_text = fn.value("arguments", "{}");

            nlohmann::json args = nlohmann::json::parse(args_text, nullptr, false);
            if (args.is_discarded()) args = nlohmann::json::object();
            if (!tool_observer_) {
                std::lock_guard<std::mutex> lock(log_mutex_);
                std::cerr << "  [tool" << (n > 1 ? " " + std::to_string(i + 1) : "") << "] "
                          << name << "(" << args_text << ")" << std::endl;
            }
            const std::string result = tools_.execute(name, args);
            if (tool_observer_) tool_observer_(name, args_text, result);
            return nlohmann::json{{"role", "tool"},
                                  {"tool_call_id", call.value("id", "")},
                                  {"name", name},
                                  {"content", result}};
        };

        if (n > 1 && batchIsReadOnly(res.tool_calls)) {
            std::vector<std::thread> pool;
            pool.reserve(n);
            for (size_t i = 0; i < n; ++i) {
                pool.emplace_back([&runOne, &toolMessages, i] { toolMessages[i] = runOne(i); });
            }
            for (auto& th : pool) th.join();
        } else {
            for (size_t i = 0; i < n; ++i) toolMessages[i] = runOne(i);
        }
        for (auto& m : toolMessages) messages_.push_back(std::move(m));
    }

    out.ok = false;
    out.error = "达到最大工具调用轮数（" + std::to_string(opts_.max_tool_rounds) + "），本轮中止";
    return out;
}

std::string Agent::run(const std::string& user_input, const LlmClient::TextDeltaFn& onDelta,
                       const std::vector<std::string>& image_paths,
                       const LlmClient::TextDeltaFn& onReasoning,
                       const LlmClient::ToolDeltaFn& onToolDelta) {
    const TurnResult r = runDetailed(user_input, onDelta, image_paths, onReasoning, onToolDelta);
    return r.ok ? r.text : ("[请求失败] " + r.error);
}

std::string ask(const std::string& prompt, AgentOptions opts) {
    Agent a(std::move(opts));
    return a.run(prompt);
}

}  // namespace agent
