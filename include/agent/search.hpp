#pragma once
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent/tools.hpp"

namespace agent {

// 搜索源：不同源之间只有"取数"方式不同，对上层统一成 SearchResult 列表
enum class SearchProvider {
    None,    // 关闭搜索
    Bing,    // 免 key，抓取 bing 搜索结果页
    Tavily,  // 需要 api_key（https://tavily.com）
    Searx,   // 需要自建/可用 SearXNG 实例，走 format=json
    Custom,  // 自定义完整 URL 模板，返回 JSON
};

std::string toString(SearchProvider p);
SearchProvider providerFromString(const std::string& s);

struct SearchConfig {
    SearchProvider provider = SearchProvider::Bing;
    std::string api_key;    // Tavily
    std::string endpoint;   // Searx 基地址，或 Custom 的 URL 模板（可用 {query} 占位）
    int max_results = 5;
    int timeout_sec = 20;
    std::string language = "zh-CN";

    nlohmann::json toJson() const;
    static SearchConfig fromJson(const nlohmann::json& j);
};

struct SearchResult {
    std::string title;
    std::string url;
    std::string snippet;
};

// 联网搜索（同步）。失败时返回空列表并填 error。
class WebSearch {
public:
    explicit WebSearch(SearchConfig cfg);

    std::vector<SearchResult> search(const std::string& query, std::string* error = nullptr);

    const SearchConfig& config() const { return cfg_; }

private:
    std::vector<SearchResult> searchBing(const std::string& q, std::string* err);
    std::vector<SearchResult> searchTavily(const std::string& q, std::string* err);
    std::vector<SearchResult> searchSearx(const std::string& q, std::string* err);
    std::vector<SearchResult> searchCustom(const std::string& q, std::string* err);

    SearchConfig cfg_;
};

// 把搜索结果整理成适合喂给模型的紧凑文本（带编号、标题、链接、摘要）
std::string formatResults(const std::string& query, const std::vector<SearchResult>& results);

// 生成一个可直接注册到 ToolRegistry 的 web_search 工具
Tool makeWebSearchTool(SearchConfig cfg);

}  // namespace agent
