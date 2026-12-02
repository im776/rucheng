// 最小可用模板：复制这个文件改成自己的程序即可
//
// 编译运行（二选一）:
//   ./scripts/run_one.sh examples/hello_agent.cpp
//   cmake --build build --target hello_agent && ./build/hello_agent
#include <cstdlib>
#include <iostream>

#include "agent/agent.hpp"
#include "agent/config.hpp"

int main() {
    agent::AgentOptions opts;

    // 优先用 config.json（没有该文件时静默跳过），再用环境变量覆盖
    std::string err;
    agent::loadConfigFile(opts, "config.json", &err);
    if (const char* k = std::getenv("DEEPSEEK_API_KEY")) opts.llm.api_key = k;

    opts.withModel("deepseek-flash")
        .withSystemPrompt("你是一个简洁的助手，回答不超过两句话。");

    if (opts.llm.api_key.empty()) {
        std::cerr << "没有 API key：设置 DEEPSEEK_API_KEY，或在 config.json 里填 api_key\n";
        return 2;
    }

    agent::Agent bot(opts);
    std::cout << bot.run("用一句话说明你能做什么。") << "\n";
    return 0;
}
