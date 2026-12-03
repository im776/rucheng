#pragma once
#include <atomic>
#include <string>

#include "agent/agent.hpp"
#include "agent/platform.hpp"

namespace agent {

struct WebConfig {
    std::string host = "127.0.0.1";
    int port = 8787;
    std::string static_dir = "web";   // index.html 所在目录
    bool open_browser = true;         // 启动后自动用系统浏览器打开
    std::string config_path = "config.json";  // 人格增删改要写回这里
};

// 极简内嵌 HTTP 服务：托管单页前端 + SSE 流式对话
class WebServer {
public:
    WebServer(AgentOptions opts, WebConfig cfg);

    // 阻塞运行直到 stop() 或收到 SIGINT
    void run();
    void stop();

    const WebConfig& config() const { return cfg_; }

private:
    AgentOptions opts_;
    WebConfig cfg_;
    std::atomic<bool> stopped_{false};
    platform::socket_t listen_fd_ = platform::kInvalidSocket;
};

}  // namespace agent
