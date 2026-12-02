#pragma once
#include <functional>
#include <string>
#include <vector>

namespace agent {

struct HttpResponse {
    long status = 0;   // HTTP 状态码，0 表示连接层失败
    std::string body;  // 响应正文
    std::string error; // libcurl 错误信息（成功时为空）

    bool ok() const { return status >= 200 && status < 300; }
};

// 极简同步 HTTP 客户端（基于 libcurl）。线程安全：只读共享 libcurl 全局状态。
class HttpClient {
public:
    HttpClient();
    ~HttpClient();
    HttpClient(const HttpClient&) = delete;
    HttpClient& operator=(const HttpClient&) = delete;

    HttpResponse postJson(const std::string& url,
                          const std::string& payload,
                          const std::vector<std::string>& headers = {},
                          long timeout_sec = 120);

    HttpResponse get(const std::string& url,
                     const std::vector<std::string>& headers = {},
                     long timeout_sec = 30,
                     const std::string& user_agent = "");

    // 流式 POST：每收到一块数据就回调（返回 false 可中止），用于 SSE
    using ChunkFn = std::function<bool(const char* data, std::size_t len)>;
    HttpResponse postStream(const std::string& url,
                           const std::string& payload,
                           const std::vector<std::string>& headers,
                           ChunkFn onChunk,
                           long timeout_sec = 300);

    // URL 查询参数转义（搜索关键词等）
    static std::string urlEncode(const std::string& raw);
};

}  // namespace agent
