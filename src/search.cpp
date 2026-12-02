#include "agent/search.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>

#include "agent/http_client.hpp"
#include <vector>
#include <cstdlib>

namespace agent {
namespace {

constexpr const char* kBrowserUA =
    "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) "
    "Chrome/120.0.0.0 Safari/537.36";

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// 去掉 HTML 标签并压缩空白
std::string stripTags(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    bool inTag = false;
    for (char c : in) {
        if (c == '<') { inTag = true; continue; }
        if (c == '>') { inTag = false; out += ' '; continue; }
        if (!inTag) out += c;
    }
    // 折叠空白
    std::string collapsed;
    bool prevSpace = true;
    for (char c : out) {
        const bool sp = std::isspace(static_cast<unsigned char>(c)) != 0;
        if (sp) {
            if (!prevSpace) collapsed += ' ';
            prevSpace = true;
        } else {
            collapsed += c;
            prevSpace = false;
        }
    }
    while (!collapsed.empty() && collapsed.back() == ' ') collapsed.pop_back();
    return collapsed;
}

// 追加一个 Unicode 码点（UTF-8 编码）
void appendUtf8(std::string& out, unsigned long cp) {
    if (cp <= 0x7F) {
        out += static_cast<char>(cp);
    } else if (cp <= 0x7FF) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp <= 0x10FFFF) {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// 常见 HTML 实体解码（含 &#123; / &#x1F600; 数字实体）
std::string decodeEntities(const std::string& in) {
    struct { const char* ent; const char* ch; } table[] = {
        {"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""},
        {"&apos;", "'"}, {"&nbsp;", " "}, {"&ensp;", " "}, {"&emsp;", " "},
        {"&hellip;", "…"}, {"&mdash;", "—"}, {"&ndash;", "–"}, {"&middot;", "·"},
        {"&lsquo;", "‘"}, {"&rsquo;", "’"}, {"&ldquo;", "“"}, {"&rdquo;", "”"},
    };
    std::string out;
    out.reserve(in.size());

    for (size_t i = 0; i < in.size();) {
        if (in[i] == '&') {
            // 数字实体：&#123; 或 &#x1F600;
            if (i + 2 < in.size() && in[i + 1] == '#') {
                size_t j = i + 2;
                const bool hex = (j < in.size() && (in[j] == 'x' || in[j] == 'X'));
                if (hex) ++j;
                const size_t digits_start = j;
                while (j < in.size() && std::isxdigit(static_cast<unsigned char>(in[j]))) ++j;
                if (j > digits_start && j < in.size() && in[j] == ';') {
                    const std::string digits = in.substr(digits_start, j - digits_start);
                    appendUtf8(out, std::strtoul(digits.c_str(), nullptr, hex ? 16 : 10));
                    i = j + 1;
                    continue;
                }
            }
            // 命名实体
            bool matched = false;
            for (const auto& e : table) {
                const size_t len = std::strlen(e.ent);
                if (in.compare(i, len, e.ent) == 0) {
                    out += e.ch;
                    i += len;
                    matched = true;
                    break;
                }
            }
            if (matched) continue;
        }
        out += in[i++];
    }
    return out;
}

std::string clean(const std::string& s) { return decodeEntities(stripTags(s)); }

// 抽取 class="b_algo" 结果块（Bing 搜索页）
std::vector<SearchResult> parseBing(const std::string& html, int max) {
    std::vector<SearchResult> out;
    size_t pos = 0;
    while (static_cast<int>(out.size()) < max) {
        const size_t start = html.find("\"b_algo\"", pos);
        if (start == std::string::npos) break;
        size_t end = html.find("</li>", start);
        if (end == std::string::npos) end = html.size();
        const std::string block = html.substr(start, end - start);
        pos = end;

        SearchResult r;
        const size_t h2 = block.find("<h2");
        if (h2 != std::string::npos) {
            const size_t href = block.find("href=\"", h2);
            if (href != std::string::npos) {
                const size_t hs = href + 6;
                const size_t he = block.find('"', hs);
                if (he != std::string::npos) r.url = block.substr(hs, he - hs);
            }
            const size_t ts = block.find('>', h2);
            const size_t te = block.find("</h2>", ts);
            if (ts != std::string::npos && te != std::string::npos) {
                r.title = clean(block.substr(ts + 1, te - ts - 1));
            }
        }
        // 摘要：优先 <p ...> ... </p>
        size_t ps = block.find("<p");
        if (ps != std::string::npos) {
            const size_t gt = block.find('>', ps);
            const size_t pe = block.find("</p>", gt);
            if (gt != std::string::npos && pe != std::string::npos) {
                r.snippet = truncateUtf8(clean(block.substr(gt + 1, pe - gt - 1)), 400);
            }
        }
        if (r.url.empty()) continue;
        if (r.title.empty()) r.title = r.url;
        out.push_back(std::move(r));
    }
    return out;
}

std::string takeField(const nlohmann::json& item, std::initializer_list<const char*> keys) {
    for (const char* k : keys) {
        if (item.contains(k)) {
            const auto& v = item[k];
            if (v.is_string()) return v.get<std::string>();
        }
    }
    return "";
}

// 通用 JSON 结果解析：results / items / data 三种常见容器
std::vector<SearchResult> parseGenericJson(const nlohmann::json& j, int max) {
    std::vector<SearchResult> out;
    const nlohmann::json* arr = nullptr;
    for (const char* key : {"results", "items", "data", "organic"}) {
        if (j.contains(key) && j[key].is_array()) { arr = &j[key]; break; }
    }
    if (!arr) return out;

    for (const auto& item : *arr) {
        if (static_cast<int>(out.size()) >= max) break;
        if (!item.is_object()) continue;
        SearchResult r;
        r.title = takeField(item, {"title", "name", "heading"});
        r.url = takeField(item, {"url", "link", "href"});
        r.snippet = takeField(item, {"snippet", "content", "description", "text", "body"});
        if (r.url.empty() && r.title.empty()) continue;
        if (r.title.empty()) r.title = r.url;
        if (r.snippet.size() > 300) r.snippet = truncateUtf8(r.snippet, 300) + "…";
        out.push_back(std::move(r));
    }
    return out;
}

}  // namespace

std::string toString(SearchProvider p) {
    switch (p) {
        case SearchProvider::Bing: return "bing";
        case SearchProvider::Tavily: return "tavily";
        case SearchProvider::Searx: return "searx";
        case SearchProvider::Custom: return "custom";
        case SearchProvider::None: break;
    }
    return "none";
}

SearchProvider providerFromString(const std::string& s) {
    const std::string v = toLower(s);
    if (v == "bing" || v == "default") return SearchProvider::Bing;
    if (v == "tavily") return SearchProvider::Tavily;
    if (v == "searx" || v == "searxng") return SearchProvider::Searx;
    if (v == "custom") return SearchProvider::Custom;
    return SearchProvider::None;
}

nlohmann::json SearchConfig::toJson() const {
    return {{"provider", toString(provider)},
            {"api_key", api_key.empty() ? "" : "***"},
            {"endpoint", endpoint},
            {"max_results", max_results},
            {"timeout_sec", timeout_sec},
            {"language", language}};
}

SearchConfig SearchConfig::fromJson(const nlohmann::json& j) {
    SearchConfig c;
    if (!j.is_object()) return c;
    if (j.contains("provider") && j["provider"].is_string()) {
        c.provider = providerFromString(j["provider"].get<std::string>());
    }
    c.api_key = j.value("api_key", c.api_key);
    c.endpoint = j.value("endpoint", c.endpoint);
    c.max_results = j.value("max_results", c.max_results);
    c.timeout_sec = j.value("timeout_sec", c.timeout_sec);
    c.language = j.value("language", c.language);
    return c;
}

WebSearch::WebSearch(SearchConfig cfg) : cfg_(std::move(cfg)) {}

std::vector<SearchResult> WebSearch::search(const std::string& query, std::string* error) {
    if (error) error->clear();
    if (query.empty()) {
        if (error) *error = "搜索关键词为空";
        return {};
    }
    switch (cfg_.provider) {
        case SearchProvider::Bing: return searchBing(query, error);
        case SearchProvider::Tavily: return searchTavily(query, error);
        case SearchProvider::Searx: return searchSearx(query, error);
        case SearchProvider::Custom: return searchCustom(query, error);
        case SearchProvider::None: break;
    }
    if (error) *error = "搜索未启用（provider=none）";
    return {};
}

std::vector<SearchResult> WebSearch::searchBing(const std::string& q, std::string* err) {
    HttpClient http;
    const int n = std::max(1, std::min(cfg_.max_results, 20));
    const std::string url = "https://cn.bing.com/search?q=" + HttpClient::urlEncode(q) +
                            "&count=" + std::to_string(n) + "&setlang=zh-Hans&mkt=zh-CN";
    const auto res = http.get(url, {"Accept-Language: zh-CN,zh;q=0.9,en;q=0.8"},
                              cfg_.timeout_sec, kBrowserUA);
    if (!res.error.empty()) {
        if (err) *err = "Bing 请求失败: " + res.error;
        return {};
    }
    if (!res.ok()) {
        if (err) *err = "Bing 返回 HTTP " + std::to_string(res.status);
        return {};
    }
    auto out = parseBing(res.body, n);
    if (out.empty() && err) *err = "Bing 页面未解析出结果（可能被风控或页面结构变化）";
    return out;
}

std::vector<SearchResult> WebSearch::searchTavily(const std::string& q, std::string* err) {
    if (cfg_.api_key.empty()) {
        if (err) *err = "Tavily 需要 api_key";
        return {};
    }
    HttpClient http;
    const std::string base = cfg_.endpoint.empty() ? "https://api.tavily.com" : cfg_.endpoint;
    nlohmann::json body = {{"api_key", cfg_.api_key},
                           {"query", q},
                           {"max_results", cfg_.max_results},
                           {"search_depth", "basic"},
                           {"include_answer", false}};
    const auto res = http.postJson(base + "/search", body.dump(), {}, cfg_.timeout_sec);
    if (!res.error.empty()) {
        if (err) *err = "Tavily 请求失败: " + res.error;
        return {};
    }
    if (!res.ok()) {
        if (err) *err = "Tavily 返回 HTTP " + std::to_string(res.status) + ": " + truncateUtf8(res.body, 200);
        return {};
    }
    const auto j = nlohmann::json::parse(res.body, nullptr, false);
    if (j.is_discarded()) {
        if (err) *err = "Tavily 响应非 JSON";
        return {};
    }
    return parseGenericJson(j, cfg_.max_results);
}

std::vector<SearchResult> WebSearch::searchSearx(const std::string& q, std::string* err) {
    if (cfg_.endpoint.empty()) {
        if (err) *err = "SearXNG 需要 endpoint（实例地址）";
        return {};
    }
    std::string base = cfg_.endpoint;
    while (!base.empty() && base.back() == '/') base.pop_back();
    HttpClient http;
    const std::string url = base + "/search?q=" + HttpClient::urlEncode(q) +
                            "&format=json&language=" + cfg_.language;
    const auto res = http.get(url, {"Accept: application/json"}, cfg_.timeout_sec);
    if (!res.error.empty()) {
        if (err) *err = "SearXNG 请求失败: " + res.error;
        return {};
    }
    if (!res.ok()) {
        if (err) *err = "SearXNG 返回 HTTP " + std::to_string(res.status) +
                        "（实例可能未开启 format=json）";
        return {};
    }
    const auto j = nlohmann::json::parse(res.body, nullptr, false);
    if (j.is_discarded()) {
        if (err) *err = "SearXNG 响应非 JSON";
        return {};
    }
    return parseGenericJson(j, cfg_.max_results);
}

std::vector<SearchResult> WebSearch::searchCustom(const std::string& q, std::string* err) {
    if (cfg_.endpoint.empty()) {
        if (err) *err = "自定义搜索需要 endpoint（URL 模板，可含 {query}）";
        return {};
    }
    std::string url = cfg_.endpoint;
    const std::string enc = HttpClient::urlEncode(q);
    if (url.find("{query}") != std::string::npos) {
        size_t pos = 0;
        while ((pos = url.find("{query}", pos)) != std::string::npos) {
            url.replace(pos, 7, enc);
            pos += enc.size();
        }
    } else {
        url += (url.find('?') == std::string::npos ? "?q=" : "&q=") + enc;
    }

    HttpClient http;
    std::vector<std::string> headers = {"Accept: application/json"};
    if (!cfg_.api_key.empty()) headers.push_back("Authorization: Bearer " + cfg_.api_key);
    const auto res = http.get(url, headers, cfg_.timeout_sec);
    if (!res.error.empty()) {
        if (err) *err = "自定义搜索请求失败: " + res.error;
        return {};
    }
    if (!res.ok()) {
        if (err) *err = "自定义搜索返回 HTTP " + std::to_string(res.status);
        return {};
    }
    const auto j = nlohmann::json::parse(res.body, nullptr, false);
    if (j.is_discarded()) {
        if (err) *err = "自定义搜索响应非 JSON: " + truncateUtf8(res.body, 160);
        return {};
    }
    return parseGenericJson(j, cfg_.max_results);
}

std::string formatResults(const std::string& query, const std::vector<SearchResult>& results) {
    if (results.empty()) return "搜索 \"" + query + "\" 没有返回结果。";
    std::string out = "搜索 \"" + query + "\" 的结果：\n";
    int i = 1;
    for (const auto& r : results) {
        out += std::to_string(i++) + ". " + r.title + "\n   " + r.url + "\n";
        if (!r.snippet.empty()) out += "   " + r.snippet + "\n";
    }
    return out;
}

Tool makeWebSearchTool(SearchConfig cfg) {
    const std::string provider_name = toString(cfg.provider);
    Tool t;
    t.name = "web_search";
    t.description =
        "联网搜索，返回若干条结果的标题、链接与摘要。用于获取实时信息、新闻、"
        "文档地址等模型知识之外的内容（当前搜索源: " + provider_name + "）。"
        "需要查多个主题时用 queries 数组一次搜完，不要拆成多次调用。";
    t.parameters = nlohmann::json{
        {"type", "object"},
        {"properties",
         {{"query", {{"type", "string"}, {"description", "单个搜索关键词"}}},
          {"queries",
           {{"type", "array"},
            {"items", {{"type", "string"}}},
            {"description", "批量搜索的关键词列表（最多 5 个），结果会合并去重"}}},
          {"max_results",
           {{"type", "integer"},
            {"description", "每个关键词返回条数，默认 " + std::to_string(cfg.max_results)}}}}},
        {"required", nlohmann::json::array()}};

    t.handler = [cfg](const nlohmann::json& args) -> std::string {
        SearchConfig local = cfg;
        if (args.contains("max_results") && args["max_results"].is_number()) {
            local.max_results = std::max(1, std::min(args["max_results"].get<int>(), 20));
        }

        std::vector<std::string> queries;
        if (args.contains("queries") && args["queries"].is_array()) {
            for (const auto& q : args["queries"]) {
                if (q.is_string() && !q.get<std::string>().empty()) {
                    queries.push_back(q.get<std::string>());
                }
            }
        }
        if (queries.empty()) {
            std::string q = args.value("query", "");
            if (q.empty()) q = args.value("q", "");
            if (!q.empty()) queries.push_back(q);
        }
        if (queries.empty()) return std::string("请提供 query 或 queries");
        if (queries.size() > 5) queries.resize(5);

        WebSearch ws(local);
        std::ostringstream os;
        std::vector<std::string> seenUrls;
        int total = 0;

        for (const auto& q : queries) {
            std::string err;
            const auto results = ws.search(q, &err);
            if (results.empty()) {
                os << (queries.size() > 1 ? "[" + q + "] " : "") << "搜索失败："
                   << (err.empty() ? "无结果" : err) << "\n";
                continue;
            }
            os << (queries.size() > 1 ? "[" + q + "] " : "") << formatResults(q, results) << "\n";
            total += static_cast<int>(results.size());
            for (const auto& r : results) seenUrls.push_back(r.url);
        }
        if (queries.size() > 1) {
            os << "共 " << queries.size() << " 个关键词，累计 " << total << " 条结果\n";
        }
        return os.str();
    };
    return t;
}

}  // namespace agent
