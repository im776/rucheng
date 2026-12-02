// 环境自检：验证 libcurl(HTTPS) + nlohmann/json 可用
#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include <iostream>
#include <string>

static size_t onWrite(void* data, size_t size, size_t nmemb, void* userp) {
    const size_t total = size * nmemb;
    static_cast<std::string*>(userp)->append(static_cast<char*>(data), total);
    return total;
}

int main() {
    curl_global_init(CURL_GLOBAL_DEFAULT);
    CURL* curl = curl_easy_init();
    if (!curl) {
        std::cerr << "curl_easy_init 失败\n";
        return 1;
    }

    std::string body;
    curl_easy_setopt(curl, CURLOPT_URL, "https://api.deepseek.com/v1/models");
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, onWrite);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);

    const CURLcode rc = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(curl);
    curl_global_cleanup();

    std::cout << "curl 版本: " << curl_version() << "\n";
    std::cout << "TLS 结果 : " << curl_easy_strerror(rc) << "\n";
    std::cout << "HTTP 状态: " << code << "  (401/403 说明 TLS+HTTP 通路正常)\n";

    // 验证 JSON 库可编译可解析
    nlohmann::json j = nlohmann::json::parse(R"({"ok":true,"n":3})", nullptr, false);
    std::cout << "JSON 库  : nlohmann " << NLOHMANN_JSON_VERSION_MAJOR << "."
              << NLOHMANN_JSON_VERSION_MINOR << "." << NLOHMANN_JSON_VERSION_PATCH
              << " 解析 ok=" << (j.is_discarded() ? "失败" : j["ok"].dump()) << "\n";

    return rc == CURLE_OK ? 0 : 1;
}
