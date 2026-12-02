// 搜索探针：直接验证某个搜索源能否取回结果
// 用法: ./build/search_probe "关键词" [provider] [endpoint]
#include <iostream>
#include <string>

#include "agent/search.hpp"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "用法: " << argv[0] << " <关键词> [bing|tavily|searx|custom] [endpoint]\n";
        return 2;
    }
    agent::SearchConfig cfg;
    if (argc >= 3) cfg.provider = agent::providerFromString(argv[2]);
    if (argc >= 4) cfg.endpoint = argv[3];
    if (const char* k = std::getenv("TAVILY_API_KEY")) cfg.api_key = k;

    std::cout << "provider=" << agent::toString(cfg.provider)
              << " max_results=" << cfg.max_results << "\n";

    agent::WebSearch ws(cfg);
    std::string err;
    const auto results = ws.search(argv[1], &err);

    if (results.empty()) {
        std::cout << "无结果。error: " << (err.empty() ? "(未说明)" : err) << "\n";
        return 1;
    }
    auto cut = [](const std::string& s, size_t n) {
        if (s.size() <= n) return s;
        size_t k = n;
        while (k > 0 && (static_cast<unsigned char>(s[k]) & 0xC0) == 0x80) --k;
        return s.substr(0, k);
    };
    std::cout << "命中 " << results.size() << " 条：\n";
    for (size_t i = 0; i < results.size(); ++i) {
        std::cout << i + 1 << ". " << results[i].title << "\n"
                  << "   " << results[i].url << "\n"
                  << "   " << cut(results[i].snippet, 120) << "\n";
    }
    return 0;
}
