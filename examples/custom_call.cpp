// 示例：把 Agent 当成库来调用，自定义 url / 模型 / 提示词 / 搜索
//
// 构建: cmake --build build --target example_embed
// 运行: DEEPSEEK_API_KEY=sk-xxx ./build/example_embed
// 无 key 时也可用本地 stub 验证:
//   python3 tests/stub_server.py 8765 &
//   RUCHENG_BASE_URL=http://127.0.0.1:8765 RUCHENG_API_KEY=dummy ./build/example_embed
#include <cstdlib>
#include <iostream>

#include "agent/agent.hpp"
#include "agent/config.hpp"

int main() {
    // 0) 从环境变量读取 key / url / 模型（没有则用默认值）
    agent::AgentOptions base;
    agent::applyEnv(base);

    // 1) 最省事：一行问答
    std::cout << "[1] " << agent::ask("用一句话说明 C++20 的 concepts 是什么。", base) << "\n\n";

    // 2) 全参数自定义：接口地址、模型、提示词、温度、搜索源
    agent::AgentOptions opts = base;
    opts.llm.base_url = base.llm.base_url;             // 可换成任何 OpenAI 兼容网关
    opts.llm.model = "deepseek-flash";                 // 或 deepseek-v4-pro
    opts.llm.temperature = 0.2;
    opts.llm.max_tokens = 1024;
    opts.system_prompt = "你是一名严谨的技术编辑，回答控制在 3 句以内，并给出出处链接。";
    opts.search.provider = agent::SearchProvider::Bing; // 免 key
    opts.search.max_results = 3;

    agent::Agent bot(opts);
    std::cout << "[2] " << bot.run("现在几点了？") << "\n\n";

    // 3) 换搜索源：Tavily（需要 key）。设置了环境变量才演示，避免无谓报错。
    if (const char* tavily = std::getenv("TAVILY_API_KEY")) {
        agent::SearchConfig sc;
        sc.provider = agent::SearchProvider::Tavily;
        sc.api_key = tavily;
        sc.max_results = 5;
        bot.setSearchConfig(sc);  // 运行期热替换搜索源
        std::cout << "[3] 已切换到 Tavily 搜索\n";
    } else {
        std::cout << "[3] 未设置 TAVILY_API_KEY，跳过 Tavily 示例"
                     "（也可用 SearXNG: opts.search.provider=Searx + endpoint）\n";
    }

    // 4) 注册自己的工具，模型会自己决定何时调用
    bot.addTool({"word_count",
                 "统计一段文本的字符数。",
                 nlohmann::json{{"type", "object"},
                                {"properties", {{"text", {{"type", "string"}}}}},
                                {"required", nlohmann::json::array({"text"})}},
                 [](const nlohmann::json& args) -> std::string {
                     const std::string s = args.value("text", "");
                     return "字符数: " + std::to_string(s.size());
                 }});
    std::cout << "[4] " << bot.run("你好世界有多少个字符？") << "\n";

    // 5) 对话历史就是 OpenAI messages 数组，可直接读写/持久化
    std::cout << "\n[history] 共 " << bot.history().size() << " 条消息\n";

    // 6) 关掉工具和搜索，退化成纯对话
    agent::AgentOptions plain = base;
    plain.system_prompt = "你是一个极简助手。";
    plain.enable_builtin_tools = false;
    plain.withSearchDisabled();
    agent::Agent chat_only(plain);
    std::cout << "[6] " << chat_only.run("你好，用一句话自我介绍一下。") << "\n";

    // 7) 运行期改模型 / 地址 / 提示词
    bot.setModel("deepseek-v4-pro");
    bot.setSystemPrompt("你现在只回答一个字：好");
    std::cout << "[7] 当前模型=" << bot.options().llm.model << "\n";

    return 0;
}
