#include "agent/http_client.hpp"

#include <curl/curl.h>

#include <algorithm>
#include <mutex>

#include "agent/interrupt.hpp"
#include <vector>
#include <cstring>

namespace agent {
namespace {

std::once_flag g_init_flag;

void ensureGlobalInit() {
    std::call_once(g_init_flag, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

size_t writeCallback(char* data, size_t size, size_t nmemb, void* userp) {
    static_cast<std::string*>(userp)->append(data, size * nmemb);
    return size * nmemb;
}

struct StreamCtx {
    HttpClient::ChunkFn on_chunk;
    std::string* tail = nullptr;      // 同时保留尾部，便于出错时看响应体
    bool aborted = false;
};

size_t streamCallback(char* data, size_t size, size_t nmemb, void* userp) {
    auto* ctx = static_cast<StreamCtx*>(userp);
    const size_t total = size * nmemb;
    if (ctx->tail && ctx->tail->size() < 4000) {
        ctx->tail->append(data, std::min<size_t>(total, 4000 - ctx->tail->size()));
    }
    if (ctx->on_chunk && !ctx->on_chunk(data, total)) {
        ctx->aborted = true;
        return 0;  // 通知 libcurl 中止传输
    }
    return total;
}

struct curl_slist* buildHeaders(const std::vector<std::string>& headers) {
    struct curl_slist* list = nullptr;
    for (const auto& h : headers) list = curl_slist_append(list, h.c_str());
    return list;
}

HttpResponse perform(const std::string& url, const std::string& payload,
                     const std::vector<std::string>& headers, long timeout_sec,
                     const std::string& user_agent) {
    ensureGlobalInit();

    HttpResponse res;
    CURL* curl = curl_easy_init();
    if (!curl) {
        res.error = "curl_easy_init 失败";
        return res;
    }

    struct curl_slist* hdrs = buildHeaders(headers);
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &res.body);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout_sec);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, user_agent.c_str());
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    // Ctrl+C 时尽快中止传输
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION,
                     +[](void*, curl_off_t, curl_off_t, curl_off_t, curl_off_t) -> int {
                         return g_interrupted ? 1 : 0;
                     });
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);

    if (payload.empty()) {
        curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L);
    } else {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, payload.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(payload.size()));
    }

    const CURLcode rc = curl_easy_perform(curl);
    if (rc != CURLE_OK) {
        res.error = curl_easy_strerror(rc);
    } else {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &res.status);
    }

    curl_slist_free_all(hdrs);
    curl_easy_cleanup(curl);
    return res;
}

}  // namespace

HttpClient::HttpClient() { ensureGlobalInit(); }
HttpClient::~HttpClient() = default;

HttpResponse HttpClient::postJson(const std::string& url, const std::string& payload,
                                  const std::vector<std::string>& headers, long timeout_sec) {
    std::vector<std::string> h = headers;
    h.push_back("Content-Type: application/json");
    return perform(url, payload, h, timeout_sec, "rucheng-agent/0.4");
}

HttpResponse HttpClient::get(const std::string& url, const std::vector<std::string>& headers,
                             long timeout_sec, const std::string& user_agent) {
    return perform(url, "", headers, timeout_sec,
                   user_agent.empty() ? std::string("rucheng-agent/0.4") : user_agent);
}

HttpResponse HttpClient::postStream(const std::string& url, const std::string& payload,
                                    const std::vector<std::string>& headers, ChunkFn onChunk,
                                    long timeout_sec) {
    ensureGlobalInit();

    HttpResponse res;
    CURL* curl = curl_easy_init();
    if (!curl) {
        res.error = "curl_easy_init 失败";
        return res;
    }

    std::vector<std::string> h = headers;
    h.push_back("Content-Type: application/json");
    h.push_back("Accept: text/event-stream");

    std::string tail;
    StreamCtx ctx{std::move(onChunk), &tail, false};

    struct curl_slist* hdrs = buildHeaders(h);
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, streamCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout_sec);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "rucheng-agent/0.4");
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION,
                     +[](void*, curl_off_t, curl_off_t, curl_off_t, curl_off_t) -> int {
                         return g_interrupted ? 1 : 0;
                     });
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, payload.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(payload.size()));

    const CURLcode rc = curl_easy_perform(curl);
    if (rc != CURLE_OK && !ctx.aborted) {
        res.error = curl_easy_strerror(rc);
    } else {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &res.status);
    }
    if (!res.ok() && tail.size() > 2000) tail.resize(2000);
    res.body = tail;

    curl_slist_free_all(hdrs);
    curl_easy_cleanup(curl);
    return res;
}

std::string HttpClient::urlEncode(const std::string& raw) {
    ensureGlobalInit();
    CURL* curl = curl_easy_init();
    if (!curl) return raw;
    char* enc = curl_easy_escape(curl, raw.c_str(), static_cast<int>(raw.size()));
    std::string out = enc ? std::string(enc) : raw;
    if (enc) curl_free(enc);
    curl_easy_cleanup(curl);
    return out;
}

}  // namespace agent
