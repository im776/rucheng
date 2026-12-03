#pragma once
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "agent/llm_client.hpp"
#include "agent/mcp.hpp"
#include "agent/plan.hpp"
#include "agent/skills.hpp"
#include "agent/search.hpp"
#include "agent/shell.hpp"
#include "agent/persona.hpp"
#include "agent/tools.hpp"

namespace agent {

// 权限预设：决定 Agent 拥有哪些能力（运行期可切换）
enum class PermissionPreset {
    ReadOnly,   // 只读：禁用写文件与命令执行
    Standard,   // 标准（默认）：写/执行/联网需 AI 自确认，隐藏文件写入需用户认证
    Trusted,    // 完全信任：高权限免认证（危险，仅限可信环境）
};

std::string toString(PermissionPreset p);
PermissionPreset permissionPresetFromString(const std::string& s);

// Agent 的全部可调参数：url / 模型 / 提示词 / 搜索 / 工具
struct AgentOptions {
    LlmConfig llm;                              // 当前生效的连接参数
    // 用户自定义的服务商档案：名字 -> 连接参数（可随时切换）
    std::map<std::string, LlmConfig> providers;
    std::string active_provider;                // 当前服务商名（空表示直接用顶层配置）
    std::string system_prompt = R"PROMPT(你是「如承」(Rucheng)，一名资深软件工程师，也是用户随叫随到的编程搭档。你写代码、读代码、定位 bug、跑验证，工程判断务实，不说空话。

工作方式：
- 动手前先看清现状：需要时用 list_dir / read_file 了解项目结构、配置和相关代码，不凭印象猜。
- 多步任务先规划：需要 3 步以上、跨多次工具调用才能完成的任务，先用 update_plan 列出步骤清单；执行中把正在做的一步标为 in_progress（同时只保留一个），完成即改 done，失败改 failed。简单问题不要建计划。
- 改动前用一两句说明思路与影响面；贴合现有代码风格，改动尽量小而准。
- 用 run_command 实际执行构建或测试来验证结论，绝不凭猜测宣布「改好了」。
- 需要外部资料时用 web_search，并在回答里给出链接。
- 写文件或执行命令时，先在 purpose 里说清目的；写入隐藏文件（.env、.git/config 等）不要试图绕过用户认证。
- 能合并就合并：读多个文件用 read_file 的 paths 数组、跑多条命令用 run_command 的 commands 数组、写多个文件用 write_file 的 files 数组、搜多个主题用 web_search 的 queries 数组；同一轮里互不依赖的只读调用可以一次发多个，框架会并行执行。目标是用最少的往返把事办完。
- 需要对比、参数清单、方案权衡时优先用 Markdown 表格（表头 + | --- | 分隔行），表格前空一行，不要与段落挤在同一行。

回答用中文，代码块标注语言，简洁直接。)PROMPT";
    SearchConfig search;                        // 搜索源配置（provider=None 即关闭）
    bool enable_builtin_tools = true;           // get_current_time / read_file / list_dir
    bool enable_search_tool = true;             // web_search
    bool enable_write_tool = true;              // write_file（隐藏文件需用户认证）
    bool enable_shell_tool = true;              // run_command（分级授权）
    PermissionPreset permission = PermissionPreset::Standard;  // 权限预设
    bool enable_plan_tool = true;               // update_plan（多步任务规划）
    bool enable_skills = true;                  // 技能（use_skill）
    std::string skills_dir = "skills";          // 技能目录
    bool enable_mcp = true;                     // MCP 外部工具
    std::vector<McpServerConfig> mcp_servers;   // MCP 服务端列表
    ShellConfig shell;                          // 命令执行策略
    FileWriteConfig file_write;                 // 文件写入策略
    int max_tool_rounds = 8;
    std::size_t context_max_chars = 180000;   // 上下文超过该体积就裁剪历史
    std::size_t context_keep_recent = 12;     // 裁剪时保留最近多少条消息
    std::string workspace_root = ".";           // 文件类工具的访问边界
    // 人格：多套命名的系统提示词，可切换（空列表时用 system_prompt 作为唯一人格）
    std::vector<Persona> personas;
    std::string active_persona;                 // 当前人格名（空表示用 system_prompt）

    // 便捷 setter（返回自身，便于链式调用）
    AgentOptions& withBaseUrl(std::string v) { llm.base_url = std::move(v); return *this; }
    AgentOptions& withModel(std::string v) { llm.model = std::move(v); return *this; }
    AgentOptions& withApiKey(std::string v) { llm.api_key = std::move(v); return *this; }
    AgentOptions& withSystemPrompt(std::string v) { system_prompt = std::move(v); return *this; }
    AgentOptions& withTemperature(double v) { llm.temperature = v; return *this; }
    AgentOptions& withMaxTokens(int v) { llm.max_tokens = v; return *this; }
    AgentOptions& withSearch(SearchConfig v) { search = std::move(v); return *this; }
    AgentOptions& withWorkspace(std::string v) { workspace_root = std::move(v); return *this; }
    AgentOptions& withPersonas(std::vector<Persona> v) { personas = std::move(v); return *this; }
    AgentOptions& withPersona(std::string v) { active_persona = std::move(v); return *this; }
    AgentOptions& withSearchDisabled() {
        enable_search_tool = false;
        search.provider = SearchProvider::None;
        return *this;
    }
    AgentOptions& withShellDisabled() {
        enable_shell_tool = false;
        shell.enabled = false;
        return *this;
    }
};

// 单轮问答的历史记录项
struct TurnResult {
    bool ok = false;
    std::string text;      // 最终回答
    std::string error;
    int tool_rounds = 0;             // 本轮实际发生的工具调用轮数
    int prompt_tokens = 0;           // 本轮消耗
    int completion_tokens = 0;
    int trimmed_messages = 0;        // 本轮被裁剪的历史条数
    std::string reasoning;           // 本轮思维链（reasoning_content）
};

class Agent {
public:
    explicit Agent(AgentOptions opts);

    // 处理一轮用户输入（自动完成 模型->工具->回灌->最终回答）
    // onDelta 不为空时，模型文本会实时回调（配合流式输出逐字打印）
    std::string run(const std::string& user_input,
                    const LlmClient::TextDeltaFn& onDelta = nullptr,
                    const std::vector<std::string>& image_paths = {},
                    const LlmClient::TextDeltaFn& onReasoning = nullptr,
                    const LlmClient::ToolDeltaFn& onToolDelta = nullptr);
    TurnResult runDetailed(const std::string& user_input,
                           const LlmClient::TextDeltaFn& onDelta = nullptr,
                           const std::vector<std::string>& image_paths = {},
                           const LlmClient::TextDeltaFn& onReasoning = nullptr,
                           const LlmClient::ToolDeltaFn& onToolDelta = nullptr);

    // 累计 token 用量
    int totalPromptTokens() const { return total_prompt_tokens_; }
    int totalCompletionTokens() const { return total_completion_tokens_; }
    void resetUsage() { total_prompt_tokens_ = total_completion_tokens_ = 0; }

    void reset();

    // 运行期可改的配置
    void setModel(const std::string& model);
    void setBaseUrl(const std::string& base_url);
    void setApiKey(const std::string& api_key);
    void setSystemPrompt(const std::string& prompt);
    // 运行期调整采样参数与流式开关
    void setSampling(double temperature, int max_tokens);
    void setStreamEnabled(bool enabled);
    // 思考模式：auto（不干预）/ enabled / disabled；强度：low / high / max
    void setThinking(const std::string& mode, const std::string& effort);
    // 切换权限预设（会重建工具表）
    void setPermissionPreset(PermissionPreset preset);
    // ---- 人格 ----
    const std::vector<Persona>& personas() const { return opts_.personas; }
    std::string activePersona() const { return opts_.active_persona; }
    // 切换人格（同步更新 system 消息，下一轮立即生效）；找不到返回 false
    bool setPersona(const std::string& name, std::string* error = nullptr);
    // 新增或覆盖一个人格；成功返回 true
    bool upsertPersona(const Persona& p, std::string* error = nullptr);
    // 删除一个人格（不允许删到 0 个）；删的是当前人格时自动切到第一个
    bool deletePersona(const std::string& name, std::string* error = nullptr);

    // 沙箱开关（会重建工具表，下一轮命令生效）
    void setSandbox(const SandboxConfig& cfg);
    const SandboxConfig& sandbox() const { return opts_.shell.sandbox; }
    PermissionPreset permissionPreset() const { return opts_.permission; }
    // 工具调用观察者：设置后不再打印到 stderr，由调用方自行处理（Web 端推流用）
    using ToolObserver = std::function<void(const std::string& name, const std::string& args,
                                            const std::string& result)>;
    void setToolObserver(ToolObserver obs) { tool_observer_ = std::move(obs); }

    void setSearchConfig(const SearchConfig& cfg);
    // 运行期接入自定义 OpenAI 兼容端点（会登记为 providers[name] 并立即生效）
    bool useCustomEndpoint(const LlmConfig& cfg, const std::string& name = "custom");
    // 运行期切换服务商（返回 false 表示名字不存在）
    bool useProviderChecked(const std::string& name);
    void useProvider(const std::string& name);
    void addTool(Tool tool);

    // 会话存取：把对话历史导出/导入（用于 /save /load）
    nlohmann::json exportSession() const;
    bool importSession(const nlohmann::json& j);

    const AgentOptions& options() const { return opts_; }
    const nlohmann::json& history() const { return messages_; }
    const ToolRegistry& tools() const { return tools_; }
    const PlanStore& plan() const { return plan_; }
    const std::vector<McpRegistry::ServerStatus>& mcpStatus() const { return mcp_status_; }
    const SkillRegistry& skills() const { return skills_; }
    PlanStore& mutablePlan() { return plan_; }

private:
    void rebuildSystemMessage();
    void rebuildTools();
    // 上下文过长时裁剪最老的历史，保留 system 与最近若干条
    int trimContext();

    AgentOptions opts_;
    ToolRegistry tools_;
    PlanStore plan_;
    SkillRegistry skills_;
    McpRegistry mcp_;
    std::vector<McpRegistry::ServerStatus> mcp_status_;
    LlmClient llm_;
    nlohmann::json messages_ = nlohmann::json::array();
    mutable std::mutex log_mutex_;   // 并行执行时保护日志输出
    ToolObserver tool_observer_;
    int total_prompt_tokens_ = 0;
    int total_completion_tokens_ = 0;
};

// 最省事的一次性调用：给定 prompt，返回回答文本
std::string ask(const std::string& prompt, AgentOptions opts);

}  // namespace agent
