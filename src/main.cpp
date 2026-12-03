#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <chrono>
#include <memory>
#include <string>
#include <thread>

#include "agent/agent.hpp"
#include "agent/approval.hpp"
#include "agent/config.hpp"
#include "agent/interrupt.hpp"
#include "agent/platform.hpp"
#include "agent/updater.hpp"
#include "agent/version.hpp"
#include "agent/web_server.hpp"

#ifdef HAVE_READLINE
#include <readline/history.h>
#include <readline/readline.h>
#include <vector>
#endif

namespace {

void printUsage(const char* prog) {
    std::cout
        << "用法: " << prog << " [选项]\n\n"
        << "模型接口\n"
        << "  --base-url <URL>        OpenAI 兼容地址，默认 https://api.deepseek.com\n"
        << "  --model <NAME>          模型名，默认 deepseek-flash\n"
        << "  --key <KEY>             API key（默认读 DEEPSEEK_API_KEY / OPENAI_API_KEY）\n"
        << "  --provider <NAME>       使用 config.json 里的某个服务商档案\n"
        << "  --list-providers        列出可用的服务商档案\n"
        << "  --test-api              探测当前接口连通性后退出\n"
        << "  --path <PATH>           接口路径，默认 /chat/completions\n"
        << "  --system-prompt <TEXT>  系统提示词\n"
        << "  --system-prompt-file <F> 从文件读系统提示词\n"
        << "  --temperature <F>       采样温度，默认 0.3\n"
        << "  --max-tokens <N>        最大输出 token，默认 2048\n"
        << "  --no-stream             关闭流式（整包返回，等全部生成完再打印）\n\n"
        << "搜索\n"
        << "  --search <PROVIDER>     bing | tavily | searx | custom | none\n"
        << "  --search-key <KEY>      tavily / 自定义源的 key\n"
        << "  --search-url <URL>      searx 实例或 custom URL 模板\n"
        << "  --max-results <N>       每次搜索条数，默认 5\n"
        << "  --no-search             关闭搜索\n\n"
        << "命令执行 / 文件写入（分级授权）\n"
        << "  只读自动放行；写/执行/联网需 AI 自行确认；写隐藏文件需用户认证\n"
        << "  --shell <on|off>        是否启用 run_command，默认 on\n"
        << "  --shell-timeout <N>     单条命令超时秒数，默认 30\n"
        << "  --no-write              关闭 write_file\n"
        << "  --sandbox <off|auto|strict>  命令沙箱（Landlock）：off 关闭 / auto 内核支持时启用（默认）\n"
        << "                          / strict 内核不支持就拒绝执行命令\n"
        << "  --sandbox-net <on|off>  沙箱内是否允许联网，默认 on（off 需 Landlock ABI 4+）\n"
        << "  --auth-token <TOKEN>    高权限认证口令（也可用 RUCHENG_AUTH_TOKEN）\n"
        << "  --allow-high            跳过用户认证直接放行高权限（危险）\n\n"
        << "其他\n"
        << "  --config <FILE>         JSON 配置，默认 config.json（存在则加载）\n"
        << "  --prompt <TEXT>         单次问答（非交互，高权限默认拒绝）\n"
        << "  --no-tools              关闭全部工具\n"
        << "  --persona <NAME>        启动时使用哪个人格（配置里 personas 的 name）\n"
        << "  --list-personas         列出配置里的全部人格后退出\n"
        << "  --web [PORT]            启动 Web UI（默认 8787），并自动打开浏览器\n"
        << "  --no-open               启动 Web UI 时不自动打开浏览器\n"
        << "  --show-config           打印生效配置后退出\n"
        << "\n交互命令: /reset /config /providers /provider <名> /plan /usage /audit\n"
        << "          /save [文件] /load [文件] /exit\n"
        << "  -h, --help              显示帮助\n";
}

std::string envOr(const char* name, const std::string& fallback = "") {
    const char* v = std::getenv(name);
    return (v && *v) ? std::string(v) : fallback;
}

std::string readFile(const std::string& path) {
    std::ifstream in(path);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// 交互式用户认证：口令优先，否则 y/N 确认
agent::ApprovalFn makeApprover(const std::string& token) {
    return [token](const std::string& what, agent::Privilege level,
                   const std::string& reason) -> bool {
        std::cerr << "\n┌─ 需要用户认证 ─────────────────────────────\n"
                  << "│ 级别: " << agent::toString(level) << "\n"
                  << "│ 操作: " << what << "\n"
                  << "│ 原因: " << reason << "\n";
        if (!token.empty()) {
            std::cerr << "│ 输入认证口令（回车改用 y/N 确认）: " << std::flush;
            std::string in;
            if (!std::getline(std::cin, in)) return false;
            if (in == token) {
                std::cerr << "└─ ✓ 口令正确，已授权\n" << std::flush;
                return true;
            }
            if (!in.empty()) {
                std::cerr << "└─ ✗ 口令错误，拒绝\n" << std::flush;
                return false;
            }
        }
        std::cerr << "│ 允许执行? 输入 y 确认，其他任意输入拒绝: " << std::flush;
        std::string ans;
        if (!std::getline(std::cin, ans)) return false;
        const bool ok = (ans == "y" || ans == "Y" || ans == "yes" || ans == "YES");
        std::cerr << (ok ? "└─ ✓ 已授权\n" : "└─ ✗ 已拒绝\n") << std::flush;
        return ok;
    };
}

}  // namespace

int main(int argc, char** argv) {
    agent::AgentOptions opts;
    std::string config_path = "config.json";
    std::string one_shot;
    std::vector<std::string> image_paths;
    std::string auth_token = envOr("RUCHENG_AUTH_TOKEN", envOr("MY_AGENT_AUTH_TOKEN"));
    bool show_config = false;

    std::string want_provider;
    bool web_mode = false;
    bool web_open_browser = true;
    int web_port = 8787;
    bool check_update = false;
    bool self_update = false;
    bool no_update_check = false;
    bool list_personas = false;
    std::string system_prompt_override;   // --system-prompt 优先于人格里的提示词
    bool list_providers = false;
    bool test_api = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--config" && i + 1 < argc) config_path = argv[i + 1];
        if (a == "--provider" && i + 1 < argc) want_provider = argv[i + 1];
    }
    std::string err;
    if (std::filesystem::exists(config_path)) {
        if (!agent::loadConfigFile(opts, config_path, &err)) {
            std::cerr << "读取配置失败: " << err << "\n";
            return 2;
        }
    }

    if (!want_provider.empty()) {
        if (!agent::useProvider(opts, want_provider)) {
            std::cerr << "未知服务商: " << want_provider << "\n可选:";
            for (const auto& n : agent::providerNames(opts)) std::cerr << " " << n;
            std::cerr << "\n（在 config.json 的 providers 里添加即可）\n";
            return 2;
        }
    }

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) {
                std::cerr << "缺少 " << a << " 的参数值\n";
                std::exit(2);
            }
            return argv[++i];
        };
        if (a == "--base-url") opts.llm.base_url = next();
        else if (a == "--model") opts.llm.model = next();
        else if (a == "--key" || a == "--api-key") opts.llm.api_key = next();
        else if (a == "--path") opts.llm.path = next();
        else if (a == "--system-prompt") system_prompt_override = next();
        else if (a == "--system-prompt-file") system_prompt_override = readFile(next());
        else if (a == "--temperature") opts.llm.temperature = std::stod(next());
        else if (a == "--max-tokens") opts.llm.max_tokens = std::stoi(next());
        else if (a == "--no-stream") opts.llm.stream = false;
        else if (a == "--search") opts.search.provider = agent::providerFromString(next());
        else if (a == "--search-key") opts.search.api_key = next();
        else if (a == "--search-url") opts.search.endpoint = next();
        else if (a == "--max-results") opts.search.max_results = std::stoi(next());
        else if (a == "--no-search") {
            opts.enable_search_tool = false;
            opts.search.provider = agent::SearchProvider::None;
        } else if (a == "--shell") {
            const std::string v = next();
            opts.enable_shell_tool = (v != "off" && v != "false" && v != "0");
            opts.shell.enabled = opts.enable_shell_tool;
        } else if (a == "--shell-timeout") {
            opts.shell.timeout_sec = std::stoi(next());
        } else if (a == "--no-write") {
            opts.enable_write_tool = false;
            opts.file_write.enabled = false;
        } else if (a == "--sandbox") {
            opts.shell.sandbox.mode = agent::sandboxModeFromString(next());
        } else if (a == "--sandbox-net") {
            const std::string v = next();
            opts.shell.sandbox.allow_network = (v != "off" && v != "false" && v != "0");
        } else if (a == "--auth-token") {
            auth_token = next();
        } else if (a == "--no-open") {
            web_open_browser = false;
        } else if (a == "--permission") {
            const std::string v = next();
            opts.permission = agent::permissionPresetFromString(v);
            switch (opts.permission) {
                case agent::PermissionPreset::ReadOnly:
                    opts.enable_write_tool = false;
                    opts.enable_shell_tool = false;
                    opts.file_write.enabled = false;
                    opts.shell.enabled = false;
                    break;
                case agent::PermissionPreset::Trusted:
                    opts.shell.allow_high_without_approval = true;
                    opts.file_write.allow_high_without_approval = true;
                    break;
                case agent::PermissionPreset::Standard:
                    break;
            }
        } else if (a == "--check-update") {
            check_update = true;
        } else if (a == "--self-update") {
            self_update = true;
        } else if (a == "--no-update-check") {
            no_update_check = true;
        } else if (a == "--allow-high") {
            opts.permission = agent::PermissionPreset::Trusted;
            opts.shell.allow_high_without_approval = true;
            opts.file_write.allow_high_without_approval = true;
        } else if (a == "--web") {
            web_mode = true;
            if (i + 1 < argc) {
                const std::string nextArg = argv[i + 1];
                if (!nextArg.empty() &&
                    nextArg.find_first_not_of("0123456789") == std::string::npos) {
                    web_port = std::stoi(nextArg);
                    ++i;
                }
            }
        } else if (a == "--persona") {
            opts.active_persona = next();
        } else if (a == "--list-personas") {
            list_personas = true;
        } else if (a == "--no-tools") {
            opts.enable_builtin_tools = false;
            opts.enable_search_tool = false;
            opts.enable_write_tool = false;
            opts.enable_shell_tool = false;
            opts.search.provider = agent::SearchProvider::None;
        } else if (a == "--config") {
            next();
        } else if (a == "--image") {
            image_paths.push_back(next());
        } else if (a == "--prompt") {
            one_shot = next();
        } else if (a == "--show-config") {
            show_config = true;
        } else if (a == "--list-providers") {
            list_providers = true;
        } else if (a == "--test-api") {
            test_api = true;
        } else if (a == "--provider") {
            want_provider = next();   // 预扫描已处理，这里消费参数防误报
        } else if (a == "-h" || a == "--help") {
            printUsage(argv[0]);
            return 0;
        } else {
            std::cerr << "未知参数: " << a << "\n\n";
            printUsage(argv[0]);
            return 2;
        }
    }

    agent::applyEnv(opts);

    std::vector<std::string> warnings;
    agent::validateOptions(opts, &warnings);
    for (const auto& w : warnings) std::cerr << "配置警告: " << w << "\n";

    // --persona 指定的可能是加载配置之后才切的人格，这里重新取一次它的提示词
    if (system_prompt_override.empty() && !opts.active_persona.empty()) {
        if (const agent::Persona* p = agent::findPersona(opts.personas, opts.active_persona);
            p != nullptr && !p->system_prompt.empty()) {
            opts.system_prompt = p->system_prompt;
        }
    }
    if (!system_prompt_override.empty()) {
        opts.system_prompt = system_prompt_override;
        if (agent::Persona* p = const_cast<agent::Persona*>(
                agent::findPersona(opts.personas, opts.active_persona))) {
            p->system_prompt = system_prompt_override;  // 本次运行有效，不写盘
        }
    }


    agent::installInterruptHandler();

    const bool interactive = one_shot.empty();
    if (interactive) {
        // 交互模式注入认证回调；单次问答模式不注入 => 高权限默认拒绝
        const auto approver = makeApprover(auth_token);
        opts.shell.approver = approver;
        opts.file_write.approver = approver;
    }

    if (list_providers) {
        const auto names = agent::providerNames(opts);
        if (names.empty()) {
            std::cout << "还没有定义服务商档案。在 config.json 里加 providers 段即可，例如：\n"
                         "  \"providers\": {\n"
                         "    \"deepseek\": {\"base_url\": \"https://api.deepseek.com\", "
                         "\"model\": \"deepseek-flash\", \"api_key\": \"$DEEPSEEK_API_KEY\"},\n"
                         "    \"ollama\": {\"base_url\": \"http://127.0.0.1:11434/v1\", "
                         "\"model\": \"qwen2.5-coder\", \"api_key\": \"ollama\"}\n"
                         "  }\n";
            return 0;
        }
        for (const auto& n : names) {
            const auto& p = opts.providers.at(n);
            std::cout << (n == opts.active_provider ? " * " : "   ") << n << "  " << p.base_url
                      << p.path << "  model=" << p.model << "\n";
        }
        std::cout << "（* 为当前生效，用 --provider <NAME> 切换）\n";
        return 0;
    }

    if (test_api) {
        std::string info;
        const bool ok = agent::testProviderApi(opts, &info);
        std::cout << (opts.active_provider.empty() ? "(直接配置)" : opts.active_provider) << ": "
                  << info << "\n";
        return ok ? 0 : 1;
    }

    if (check_update || self_update) {
        agent::UpdateConfig uc;
        uc.check = true;
        const auto info = agent::checkForUpdate(uc, agent::kVersion);
        std::cout << "当前版本: v" << info.current << "\n";
        if (!info.error.empty() && !info.checked) {
            std::cout << "检查失败: " << info.error << "\n";
            return 1;
        }
        std::cout << "最新版本: v" << info.latest
                  << (info.available ? "（有更新）" : "（已是最新）") << "\n";
        if (!info.release_url.empty()) std::cout << "发布页: " << info.release_url << "\n";
        if (self_update) {
            std::string msg;
            const bool ok = agent::downloadAndReplace(info, &msg);
            std::cout << (ok ? "✓ " : "✗ ") << msg << "\n";
            return ok ? 0 : 1;
        }
        return info.available ? 0 : 0;
    }

    if (show_config) {
        std::cout << "生效配置:\n" << agent::describe(opts);
        return 0;
    }

    if (opts.llm.api_key.empty()) {
        std::cerr << "未提供 API key。设置 DEEPSEEK_API_KEY 环境变量，或用 --key 传入。\n";
        return 2;
    }

    if (web_mode) {
        agent::WebConfig wc;
        wc.port = web_port;
        wc.open_browser = web_open_browser;
        wc.static_dir = (std::filesystem::path(opts.workspace_root) / "web").string();
        wc.config_path = config_path;
        agent::WebServer server(opts, wc);
        server.run();
        return 0;
    }

    if (!no_update_check) {
        // 后台静默检查，有新版本才提示一行；不阻塞启动
        std::thread([&opts] {
            agent::UpdateConfig uc;
            const auto info = agent::checkForUpdate(uc, agent::kVersion);
            if (info.checked && info.available) {
                std::cerr << "\n[提示] 有新版本 v" << info.latest << "（当前 v" << info.current
                          << "）。运行 `" << "rucheng --self-update` 或访问 "
                          << info.release_url << "\n";
            }
        }).detach();
    }

    agent::Agent bot(opts);
    const auto& names = bot.tools().names();

    if (list_personas) {
        std::cout << "人格（共 " << bot.personas().size() << " 个，当前："
                  << bot.activePersona() << "）\n";
        for (const auto& p : bot.personas()) {
            const bool cur = (p.name == bot.activePersona());
            std::cout << (cur ? "  * " : "    ") << p.name;
            if (!p.description.empty()) std::cout << "  " << p.description;
            std::cout << "\n";
        }
        return 0;
    }
    std::cout << "如承 (Rucheng) " << agent::kVersionLabel
              << (opts.active_provider.empty() ? "" : " [" + opts.active_provider + "]")
              << " | " << opts.llm.model << " @ " << opts.llm.base_url
              << " | 人格: " << bot.activePersona()
              << "\n  搜索: " << agent::toString(opts.search.provider) << " | 工具: ";
    for (size_t i = 0; i < names.size(); ++i) std::cout << (i ? "," : "") << names[i];
    {
        const auto st = agent::probeSandbox();
        const auto mode = opts.shell.sandbox.mode;
        std::cout << "\n  沙箱: " << agent::toString(mode);
        if (mode == agent::SandboxMode::Off) {
            std::cout << "（命令与主进程同权限）";
        } else if (!st.supported) {
            std::cout << "（" << st.reason
                      << (mode == agent::SandboxMode::Strict ? " → 将拒绝执行命令" : " → 照常执行")
                      << "）";
        } else {
            std::cout << "（" << st.reason << " · 写限工作目录/临时目录 · 联网"
                      << (opts.shell.sandbox.allow_network ? "允许" : "禁止") << "）";
        }
    }
    std::cout << "\n  授权: 只读=自动 | 写/执行/联网=AI自行确认 | 隐藏文件写=用户认证"
              << (opts.shell.allow_high_without_approval ? " [已放开high!]" : "")
              << (interactive ? "" : " | 非交互: 高权限将拒绝")
              << "\n输入问题开始对话；/reset 清上下文，/config 看配置，/providers 切换服务商，/usage 看用量，/plan 看任务清单，/skills 看技能，/audit 看审计，/exit 退出。\n";

    // 流式输出：模型逐字返回时实时打印
    auto streamToStdout = [](bool& saw) {
        return [&saw](const std::string& delta) {
            std::cout << delta << std::flush;
            saw = true;
        };
    };

    unsigned last_plan_rev = bot.plan().revision();
    auto printPlanIfChanged = [&bot, &last_plan_rev]() {
        if (bot.plan().revision() == last_plan_rev) return;
        last_plan_rev = bot.plan().revision();
        std::cout << "\n" << bot.plan().render() << std::flush;
    };

    auto printUsage = [](const agent::TurnResult& r) {
        if (r.prompt_tokens == 0 && r.completion_tokens == 0) return;
        std::cout << "\n  · tokens ↑" << r.prompt_tokens << " ↓" << r.completion_tokens;
        if (r.trimmed_messages > 0) std::cout << " · 已裁剪 " << r.trimmed_messages << " 条历史";
        std::cout << std::flush;
    };

    // 工具调用参数生成中：在 stderr 打一行可覆盖的进度，避免 CLI 看起来卡住
    auto streamToolCall = []() {
        auto last = std::make_shared<std::chrono::steady_clock::time_point>(
            std::chrono::steady_clock::now() - std::chrono::seconds(1));
        return [last](int index, const std::string& name, const std::string& argsSoFar) {
            const auto now = std::chrono::steady_clock::now();
            if (now - *last < std::chrono::milliseconds(120)) return;  // 限流
            *last = now;
            std::cerr << "\r  [工具生成中] #" << index + 1 << " " << name << " … "
                      << argsSoFar.size() << " 字节   " << std::flush;
        };
    };

    auto streamReasoning = [](bool& saw) {
        return [&saw](const std::string& delta) {
            if (!saw) {
                std::cerr << "\n  (思考中) " << std::flush;
                saw = true;
            }
            std::cerr << delta << std::flush;
        };
    };

    if (!one_shot.empty()) {
        bool saw = false;
        bool reasonSaw = false;
        const auto r = bot.runDetailed(one_shot, streamToStdout(saw), image_paths,
                                      streamReasoning(reasonSaw), streamToolCall());
        if (reasonSaw) std::cerr << "\n" << std::flush;
        if (!saw) std::cout << (r.ok ? r.text : "[请求失败] " + r.error);
        printPlanIfChanged();
        printUsage(r);
        std::cout << "\n";
        return r.ok ? 0 : 1;
    }

    const std::string audit_path =
        (std::filesystem::path(opts.workspace_root) / ".agent_audit.log").string();

    // 行编辑与历史：只在终端里启用（管道/脚本走普通 getline，便于测试）
#ifdef HAVE_READLINE
    const bool tty = agent::platform::isatty_stdin();
#endif
    const std::string history_file =
        (std::filesystem::path(opts.workspace_root) / ".agent_history").string();
#ifdef HAVE_READLINE
    if (tty) {
        using_history();
        read_history(history_file.c_str());
    }
#endif

    std::string line;
    while (true) {
        line.clear();
        bool eof = false;
#ifdef HAVE_READLINE
        if (tty) {
            char* raw = readline("\n你> ");
            if (!raw) {
                eof = true;
            } else {
                line = raw;
                std::free(raw);
                if (!line.empty()) add_history(line.c_str());
            }
        } else
#endif
        {
            std::cout << "\n你> " << std::flush;
            if (!std::getline(std::cin, line)) eof = true;
        }
        if (eof) break;
        if (agent::g_interrupted) {
            std::cout << "\n(已中断)\n";
            agent::clearInterrupt();
            break;
        }
        if (line == "/exit" || line == "/quit") break;
        if (line == "/reset") { bot.reset(); std::cout << "(上下文已清空)\n"; continue; }
        if (line == "/config") { std::cout << agent::describe(opts); continue; }
        if (line == "/providers") {
            for (const auto& n : agent::providerNames(opts)) {
                const auto& p = opts.providers.at(n);
                std::cout << (n == opts.active_provider ? " * " : "   ") << n << "  "
                          << p.base_url << p.path << "  model=" << p.model << "\n";
            }
            continue;
        }
        if (line.rfind("/provider ", 0) == 0) {
            const std::string name = line.substr(10);
            if (bot.useProviderChecked(name)) {
                opts.llm = bot.options().llm;
                opts.active_provider = name;
                std::cout << "(已切换到 " << name << ": " << opts.llm.model << " @ "
                          << opts.llm.base_url << ")\n";
            } else {
                std::cout << "(没有这个服务商: " << name << "，用 /providers 查看)\n";
            }
            continue;
        }
        if (line == "/api") {
            std::cout << "当前: " << (opts.active_provider.empty() ? "(直接配置)" : opts.active_provider)
                      << "\n  " << opts.llm.base_url << opts.llm.path << "\n  model="
                      << opts.llm.model << "\n";
            continue;
        }
        if (line.rfind("/save", 0) == 0) {
            std::string path = line.size() > 6 ? line.substr(6) : "session.json";
            std::ofstream out(path);
            if (!out) {
                std::cout << "(无法写入 " << path << ")\n";
                continue;
            }
            out << bot.exportSession().dump(2);
            std::cout << "(会话已保存到 " << path << "，共 "
                      << bot.history().size() << " 条消息)\n";
            continue;
        }
        if (line.rfind("/load", 0) == 0) {
            std::string path = line.size() > 6 ? line.substr(6) : "session.json";
            std::ifstream in(path);
            if (!in) {
                std::cout << "(找不到会话文件 " << path << ")\n";
                continue;
            }
            const auto j = nlohmann::json::parse(in, nullptr, false);
            if (j.is_discarded() || !bot.importSession(j)) {
                std::cout << "(会话文件格式不对，或缺少 system 消息)\n";
                continue;
            }
            std::cout << "(已恢复会话，共 " << bot.history().size() << " 条消息)\n";
            continue;
        }
        if (line == "/skills") {
            const auto& reg = bot.skills();
            if (reg.empty()) {
                std::cout << "(没有加载到技能，检查 skills 目录)\n";
            } else {
                for (const auto& sk : reg.all()) {
                    std::cout << "  " << sk.name;
                    if (!sk.description.empty()) std::cout << "  " << sk.description;
                    std::cout << "\n";
                }
            }
            continue;
        }
        if (line == "/plan") {
            std::cout << bot.plan().render();
            continue;
        }
        if (line == "/plan clear") {
            bot.mutablePlan().clear();
            last_plan_rev = bot.plan().revision();
            std::cout << "(计划已清空)\n";
            continue;
        }
        if (line == "/usage") {
            std::cout << "累计 tokens: ↑" << bot.totalPromptTokens() << "  ↓"
                      << bot.totalCompletionTokens() << "\n";
            continue;
        }
        if (line == "/persona") {
            std::cout << "人格（共 " << bot.personas().size() << " 个）\n";
            for (const auto& p : bot.personas()) {
                std::cout << (p.name == bot.activePersona() ? "  * " : "    ") << p.name;
                if (!p.description.empty()) std::cout << "  " << p.description;
                std::cout << "\n";
            }
            std::cout << "用法: /persona <名字> 切换\n";
            continue;
        }
        if (line.rfind("/persona ", 0) == 0) {
            const std::string name = line.substr(9);
            std::string perr;
            if (bot.setPersona(name, &perr)) {
                std::cout << "(已切换到人格「" << name << "」)\n";
            } else {
                std::cout << "(" << perr << ")\n";
            }
            continue;
        }
        if (line == "/sandbox") {
            const auto st = agent::probeSandbox();
            const auto mode = bot.sandbox().mode;
            std::cout << "沙箱: " << agent::toString(mode) << " | 联网: "
                      << (bot.sandbox().allow_network ? "允许" : "禁止") << " | 平台: "
                      << (st.supported ? st.reason : st.reason) << "\n";
            std::cout << "可写目录: ";
            for (const auto& p : agent::defaultWritablePaths(bot.options().workspace_root)) {
                std::cout << p << " ";
            }
            std::cout << "\n用法: /sandbox off | /sandbox auto | /sandbox strict | /sandbox net on|off\n";
            continue;
        }
        if (line.rfind("/sandbox ", 0) == 0) {
            const std::string arg = line.substr(9);
            agent::SandboxConfig cfg = bot.sandbox();
            if (arg == "net on" || arg == "net off") {
                cfg.allow_network = (arg == "net on");
            } else {
                cfg.mode = agent::sandboxModeFromString(arg, cfg.mode);
            }
            bot.setSandbox(cfg);
            std::cout << "(沙箱已设为 " << agent::toString(cfg.mode) << "，联网"
                      << (cfg.allow_network ? "允许" : "禁止") << "，下一轮命令生效)\n";
            continue;
        }
        if (line == "/audit") {
            std::ifstream in(audit_path);
            if (!in) { std::cout << "(暂无审计记录)\n"; continue; }
            std::string l;
            int n = 0;
            while (std::getline(in, l)) ++n;
            std::cout << "审计日志: " << audit_path << "（共 " << n << " 条）\n";
            continue;
        }
        if (line.empty()) continue;
        std::cout << "Agent> " << std::flush;
        bool saw = false;
        bool reasonSaw = false;
        const auto r = bot.runDetailed(line, streamToStdout(saw), image_paths,
                                      streamReasoning(reasonSaw), streamToolCall());
        if (reasonSaw) std::cerr << "\n" << std::flush;
        if (!saw) std::cout << (r.ok ? r.text : "[请求失败] " + r.error);
        printPlanIfChanged();
        printUsage(r);
        std::cout << "\n";
        image_paths.clear();  // 图片只附加一次
    }

#ifdef HAVE_READLINE
    if (tty) write_history(history_file.c_str());
#endif
    return 0;
}
