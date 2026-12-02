// 服务商档案单测：环境变量展开、档案切换、自定义 header 解析
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

#include "agent/agent.hpp"
#include "agent/config.hpp"

namespace fs = std::filesystem;

namespace {
int failures = 0;

void expect(bool cond, const std::string& what) {
    std::cout << (cond ? "  ✓ " : "  ✗ ") << what << "\n";
    if (!cond) ++failures;
}

void expectEq(const std::string& got, const std::string& want, const std::string& what) {
    const bool ok = got == want;
    std::cout << (ok ? "  ✓ " : "  ✗ ") << what << " = \"" << got << "\"";
    if (!ok) std::cout << "（期望 \"" << want << "\"）";
    std::cout << "\n";
    if (!ok) ++failures;
}
}  // namespace

int main() {
    using namespace agent;

    std::cout << "=== 环境变量展开 ===\n";
    {
        setenv("PT_KEY", "sk-abc", 1);
        expectEq(expandEnv("$PT_KEY"), "sk-abc", "$VAR");
        expectEq(expandEnv("${PT_KEY}"), "sk-abc", "${VAR}");
        expectEq(expandEnv("Bearer $PT_KEY!"), "Bearer sk-abc!", "混合文本");
        expectEq(expandEnv("$NOT_SET_VAR_XYZ"), "", "未定义变量展开为空");
        expectEq(expandEnv("no-var-here"), "no-var-here", "无变量原样返回");
        unsetenv("PT_KEY");
    }

    std::cout << "\n=== 从配置文件加载多个服务商 ===\n";
    const std::string cfg_path = "provider_test_tmp.json";
    setenv("PT_DS_KEY", "sk-from-env", 1);
    setenv("PT_ORG", "org-42", 1);
    {
        std::ofstream(cfg_path) << R"({
  "provider": "gateway",
  "providers": {
    "local": {
      "base_url": "http://127.0.0.1:11434/v1",
      "model": "qwen2.5-coder",
      "api_key": "ollama"
    },
    "gateway": {
      "base_url": "https://gw.example.com/v1",
      "model": "gw-model",
      "api_key": "$PT_DS_KEY",
      "path": "/chat/completions",
      "headers": { "X-Org-Id": "$PT_ORG", "X-Static": "fixed" }
    }
  },
  "model": "gw-model"
})";
    }

    AgentOptions opts;
    std::string err;
    const bool loaded = loadConfigFile(opts, cfg_path, &err);
    expect(loaded, "配置文件加载成功");
    expectEq(opts.active_provider, "gateway", "选中 provider");
    expectEq(opts.llm.base_url, "https://gw.example.com/v1", "使用档案的 base_url");
    expectEq(opts.llm.model, "gw-model", "使用档案的 model");
    expectEq(opts.llm.api_key, "sk-from-env", "api_key 从环境变量展开");
    expectEq(opts.llm.headers.count("X-Org-Id") ? opts.llm.headers.at("X-Org-Id") : "",
             "org-42", "header 值支持环境变量");
    expectEq(opts.llm.headers.count("X-Static") ? opts.llm.headers.at("X-Static") : "", "fixed",
             "静态 header 保留");
    expect(opts.providers.size() == 2, "载入 2 个档案（实际 " +
                                          std::to_string(opts.providers.size()) + "）");

    std::cout << "\n=== 档案列表与切换 ===\n";
    {
        const auto names = providerNames(opts);
        expect(names.size() == 2 && names[0] == "gateway" && names[1] == "local",
               "providerNames 按名字排序");
    }
    {
        expect(useProvider(opts, "local"), "切换到 local 成功");
        expectEq(opts.active_provider, "local", "active_provider 更新");
        expectEq(opts.llm.model, "qwen2.5-coder", "模型随档案切换");
        expectEq(opts.llm.api_key, "ollama", "key 随档案切换");
        expect(opts.llm.headers.empty(), "切到无 header 的档案后 header 清空");
    }
    {
        expect(!useProvider(opts, "does-not-exist"), "切换不存在的档案返回 false");
        expectEq(opts.active_provider, "local", "失败时保持原档案");
    }

    std::cout << "\n=== Agent 运行期切换 ===\n";
    {
        opts.llm.api_key = "dummy";  // 只验证配置切换，不实际请求
        Agent bot(opts);
        expectEq(bot.options().llm.model, "qwen2.5-coder", "构造后为 local 档案");
        expect(bot.useProviderChecked("gateway"), "Agent 切换档案成功");
        expectEq(bot.options().llm.model, "gw-model", "Agent 内模型已切换");
        expectEq(bot.options().llm.base_url, "https://gw.example.com/v1", "Agent 内地址已切换");
        expect(!bot.useProviderChecked("nope"), "Agent 拒绝未知档案");
    }

    std::cout << "\n=== 错误处理 ===\n";
    {
        const std::string bad = "provider_test_bad.json";
        std::ofstream(bad) << R"({"provider": "missing", "providers": {"a": {}}})";
        AgentOptions o2;
        std::string e2;
        const bool ok = loadConfigFile(o2, bad, &e2);
        expect(!ok, "provider 指向不存在的档案时报错");
        expect(e2.find("不存在") != std::string::npos, "错误信息说明原因");
        fs::remove(bad);
    }

    fs::remove(cfg_path);
    unsetenv("PT_DS_KEY");
    unsetenv("PT_ORG");

    std::cout << "\n" << (failures == 0 ? "全部通过 ✅" : "有失败 ❌")
              << "（失败数: " << failures << "）\n";
    return failures == 0 ? 0 : 1;
}
