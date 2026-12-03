#include "agent/web_server.hpp"


#include <chrono>
#include <memory>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent/config.hpp"

#include <algorithm>
#include <ctime>
#include "agent/interrupt.hpp"
#include "agent/http_client.hpp"
#include "agent/platform.hpp"
#include "agent/updater.hpp"
#include "agent/sandbox.hpp"
#include "agent/vision.hpp"
#include "agent/plan.hpp"
#include "agent/skills.hpp"
#include <cctype>

namespace fs = std::filesystem;

namespace agent {
namespace {

constexpr const char* kJson = "application/json; charset=utf-8";
constexpr const char* kVersion = "0.4.0";

// ---------------------------------------------------------------------------
// 结构化日志：同时写 stderr 与 .agent_web.log，出错后可追溯
// ---------------------------------------------------------------------------
std::mutex g_log_mutex;
std::string g_log_path;          // 由 run() 设置
std::chrono::steady_clock::time_point g_started;

std::string nowStamp() {
    const auto t = std::time(nullptr);
    std::tm tm{};
    platform::localTime(t, &tm);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%H:%M:%S", &tm);
    return buf;
}

void logLine(const std::string& level, const std::string& msg) {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    const std::string line = "[" + nowStamp() + "] " + level + " " + msg + "\n";
    std::cerr << line << std::flush;
    if (!g_log_path.empty()) {
        std::ofstream out(g_log_path, std::ios::app);
        if (out) out << line;
    }
}

// 每个连接线程的请求上下文（供 respond 记录状态码与耗时）
thread_local std::string tl_path;
thread_local std::chrono::steady_clock::time_point tl_start;

void logInfo(const std::string& m) { logLine("INFO ", m); }
void logWarn(const std::string& m) { logLine("WARN ", m); }
void logError(const std::string& m) { logLine("ERROR", m); }

// 把底层错误归类，给用户可执行的解释
nlohmann::json describeError(const std::string& err) {
    nlohmann::json out = {{"kind", "unknown"}, {"raw", err}, {"hint", ""}, {"status", 0}};

    if (err.rfind("HTTP ", 0) == 0) {
        int status = 0;
        try {
            status = std::stoi(err.substr(5, 3));
        } catch (...) {
        }
        out["status"] = status;
        if (status == 401 || status == 403) {
            out["kind"] = "auth";
            out["hint"] = "API Key 无效或没有权限：检查设置里的 API Key / 服务商是否正确";
        } else if (status == 402) {
            out["kind"] = "balance";
            out["hint"] = "账户余额不足，请到服务商后台充值";
        } else if (status == 429) {
            out["kind"] = "rate_limit";
            out["hint"] = "触发限流：稍等几秒再试，或降低并发/上下文长度";
        } else if (status == 404) {
            out["kind"] = "not_found";
            out["hint"] = "接口地址或路径不对：base_url 是否含 /v1、path 是否为 /chat/completions";
        } else if (status >= 500) {
            out["kind"] = "upstream";
            out["hint"] = "服务商侧故障，稍后重试；已自动重试过若干次";
        } else {
            out["kind"] = "http";
            out["hint"] = "请求被拒绝，详情见下方响应体";
        }
        return out;
    }
    if (err.find("网络错误") != std::string::npos || err.find("Couldn't connect") != std::string::npos ||
        err.find("Timeout") != std::string::npos || err.find("timed out") != std::string::npos) {
        out["kind"] = "network";
        out["hint"] = "连不上服务端：检查网络/代理，或服务商地址是否可达（--test-api 可先验证）";
        return out;
    }
    if (err.find("重试") != std::string::npos) {
        out["kind"] = "retry_exhausted";
        out["hint"] = "多次重试仍失败，详见原始错误";
        return out;
    }
    if (err.find("API key") != std::string::npos || err.find("key") != std::string::npos) {
        out["kind"] = "auth";
        out["hint"] = "缺少或未配置 API Key";
        return out;
    }
    return out;
}

std::string readFileOr(const std::string& path, const std::string& fallback) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return fallback;
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::string contentTypeFor(const std::string& path) {
    if (path.size() >= 4 && path.compare(path.size() - 4, 4, ".css") == 0) return "text/css; charset=utf-8";
    if (path.size() >= 3 && path.compare(path.size() - 3, 3, ".js") == 0) return "text/javascript; charset=utf-8";
    if (path.size() >= 4 && path.compare(path.size() - 4, 4, ".svg") == 0) return "image/svg+xml";
    return "text/html; charset=utf-8";
}

struct Request {
    std::string method;
    std::string path;
    std::string query;
    std::map<std::string, std::string> headers;
    std::string body;
};

bool sendAll(platform::socket_t fd, const std::string& data) {
    return platform::netSendAll(fd, data.data(), data.size()) == 0;
}

std::string readRequest(platform::socket_t fd, Request* req) {
    std::string buffer;
    char buf[8192];
    size_t header_end = std::string::npos;
    while ((header_end = buffer.find("\r\n\r\n")) == std::string::npos) {
        const long n = platform::netRecv(fd, buf, sizeof(buf), 30000);
        if (n <= 0) return "读取请求失败";
        buffer.append(buf, static_cast<size_t>(n));
        if (buffer.size() > 1024 * 1024) return "请求头过大";
    }

    const std::string head = buffer.substr(0, header_end);
    std::istringstream hs(head);
    std::string line;
    std::getline(hs, line);
    {
        std::istringstream ls(line);
        std::string target;
        ls >> req->method >> target;
        const auto q = target.find('?');
        if (q == std::string::npos) {
            req->path = target;
        } else {
            req->path = target.substr(0, q);
            req->query = target.substr(q + 1);
        }
    }
    while (std::getline(hs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string name = line.substr(0, colon);
        for (auto& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        std::string value = line.substr(colon + 1);
        while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.erase(0, 1);
        req->headers[name] = value;
    }

    size_t length = 0;
    if (req->headers.count("content-length")) {
        length = static_cast<size_t>(std::stoul(req->headers["content-length"]));
        if (length > 16 * 1024 * 1024) return "请求体过大";
    }
    req->body = buffer.substr(header_end + 4);
    while (req->body.size() < length) {
        const long n = platform::netRecv(fd, buf, sizeof(buf), 30000);
        if (n <= 0) break;
        req->body.append(buf, static_cast<size_t>(n));
    }
    return "";
}

void respond(platform::socket_t fd, int status, const std::string& type, const std::string& body) {
    {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - tl_start)
                            .count();
        const std::string line = "← " + std::to_string(status) + " " + tl_path + " " +
                                 std::to_string(ms) + "ms";
        if (status >= 500) logError(line);
        else if (status >= 400) logWarn(line);
        else logInfo(line);
    }
    std::string head = "HTTP/1.1 " + std::to_string(status) + " OK\r\n";
    if (status == 404) head = "HTTP/1.1 404 Not Found\r\n";
    if (status == 500) head = "HTTP/1.1 500 Internal Server Error\r\n";
    head += "Content-Type: " + type + "\r\n";
    head += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    head += "Cache-Control: no-store\r\n";
    head += "Connection: close\r\n\r\n";
    sendAll(fd, head + body);
}

void respondJson(platform::socket_t fd, int status, const nlohmann::json& j) {
    respond(fd, status, kJson, j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
}

// SSE 写入器：一条事件 = "event: <name>\ndata: <json>\n\n"
class SseWriter {
public:
    explicit SseWriter(platform::socket_t fd) : fd_(fd) {}

    bool open() {
        const std::string head =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: text/event-stream; charset=utf-8\r\n"
            "Cache-Control: no-cache, no-store\r\n"
            "Connection: close\r\n"
            "X-Accel-Buffering: no\r\n\r\n";
        return sendAll(fd_, head);
    }

    bool event(const std::string& name, const nlohmann::json& data) {
        std::string payload = "event: " + name + "\ndata: " +
                              data.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) +
                              "\n\n";
        return sendAll(fd_, payload);
    }

private:
    platform::socket_t fd_;
};

}  // namespace

WebServer::WebServer(AgentOptions opts, WebConfig cfg)
    : opts_(std::move(opts)), cfg_(std::move(cfg)) {}

void WebServer::stop() {
    stopped_ = true;
    if (listen_fd_ >= 0) {
        platform::netShutdownBoth(listen_fd_);
        platform::netClose(listen_fd_);
        listen_fd_ = -1;
    }
}

void WebServer::run() {
    g_log_path = (fs::path(opts_.workspace_root) / ".agent_web.log").string();
    g_started = std::chrono::steady_clock::now();

    platform::netInit();

    int bound_port = cfg_.port;
    bool bound = false;
    std::string last_err;
    for (int attempt = 0; attempt < 10 && !bound; ++attempt) {
        const auto sock = platform::netListen(cfg_.host, bound_port, &last_err);
        if (sock != platform::kInvalidSocket) {
            listen_fd_ = sock;
            bound = true;
            break;
        }
        logWarn("端口 " + std::to_string(bound_port) + " 绑定失败（" + last_err +
                "），尝试 " + std::to_string(bound_port + 1));
        ++bound_port;
    }
    if (!bound) {
        logError("连续 10 个端口都绑定失败，放弃启动（检查是否有旧的 rucheng --web 在跑）");
        listen_fd_ = platform::kInvalidSocket;
        return;
    }
    cfg_.port = bound_port;

    const std::string ui_url = "http://" + cfg_.host + ":" + std::to_string(cfg_.port) + "/";
    std::cout << "如承 Web UI: " << ui_url << "\n"
              << "  模型: " << opts_.llm.model << " @ " << opts_.llm.base_url << "\n"
              << "  日志: " << g_log_path << "（界面设置里可查看）\n"
              << "  Ctrl+C 退出\n"
              << std::flush;
    logInfo("Web UI 启动 port=" + std::to_string(cfg_.port) + " model=" + opts_.llm.model +
            " base_url=" + opts_.llm.base_url);
    if (cfg_.open_browser) {
        const bool ok = platform::openUrl(ui_url);
        logInfo(std::string("自动打开浏览器: ") + (ok ? "已派发" : "失败（可用 --no-open 关闭）"));
    }

    // 会话状态（单用户场景，进程内共享）
    Agent bot(opts_);
    std::mutex bot_mutex;

    // 会话文件目录（刷新页面/重启后可恢复）
    const std::string session_dir =
        (fs::path(opts_.workspace_root) / ".agent_sessions").string();
    std::error_code dirEc;
    fs::create_directories(session_dir, dirEc);

    // 当前会话 id 与标题；保存到磁盘，供 /api/sessions 列出与恢复
    std::string current_session_id;
    {
        const auto now = std::chrono::system_clock::now();
        const std::time_t t = std::chrono::system_clock::to_time_t(now);
        std::tm tm{};
        platform::localTime(t, &tm);
        char buf[32];
        std::strftime(buf, sizeof(buf), "%Y%m%d-%H%M%S", &tm);
        current_session_id = buf;
    }

    auto saveSession = [&](const std::string& title) {
        try {
            nlohmann::json j = bot.exportSession();
            j["id"] = current_session_id;
            j["updated"] = std::time(nullptr);
            j["title"] = title.empty() ? "未命名会话" : truncateUtf8(title, 60);
            std::ofstream out(fs::path(session_dir) / (current_session_id + ".json"));
            if (out) {
                // 容错 dump：即使混入非法 UTF-8 也只替换字符，绝不抛异常
                out << j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
            }
        } catch (const std::exception& e) {
            logError(std::string("保存会话失败: ") + e.what());
        }
    };

    auto loadSession = [&](const std::string& id, std::string* err) -> bool {
        const auto path = fs::path(session_dir) / (id + ".json");
        std::ifstream in(path);
        if (!in) {
            if (err) *err = "会话不存在: " + id;
            return false;
        }
        const auto j = nlohmann::json::parse(in, nullptr, false);
        if (j.is_discarded() || !bot.importSession(j)) {
            if (err) *err = "会话文件损坏: " + id;
            return false;
        }
        current_session_id = id;
        return true;
    };

    while (!stopped_) {
        const platform::socket_t fd = platform::netAccept(listen_fd_);
        if (fd == platform::kInvalidSocket) {
            if (stopped_ || g_interrupted) break;
            continue;
        }

        std::thread([this, fd, &bot, &bot_mutex, &session_dir, &current_session_id,
                     &saveSession, &loadSession] {
          try {
            Request req;
            tl_path.clear();
            tl_start = std::chrono::steady_clock::now();
            const std::string err = readRequest(fd, &req);
            tl_path = req.method + " " + req.path;
            logInfo("→ " + tl_path + (req.body.empty() ? "" : " (" + std::to_string(req.body.size()) + "B)"));
            if (!err.empty()) {
                respondJson(fd, 400, {{"error", err}});
                platform::netClose(fd);
                return;
            }

            // ---- 静态资源 ----
            if (req.method == "GET" && (req.path == "/" || req.path == "/index.html")) {
                const std::string file = (fs::path(cfg_.static_dir) / "index.html").string();
                const std::string html = readFileOr(file, "");
                if (html.empty()) {
                    respond(fd, 404, "text/plain; charset=utf-8",
                            "找不到前端文件: " + fs::absolute(file).string());
                } else {
                    respond(fd, 200, "text/html; charset=utf-8", html);
                }
                platform::netClose(fd);
                return;
            }
            if (req.method == "GET" && req.path.rfind("/static/", 0) == 0) {
                const std::string rel = req.path.substr(std::strlen("/static/"));
                const std::string file = (fs::path(cfg_.static_dir) / rel).string();
                const std::string data = readFileOr(file, "");
                if (data.empty()) respond(fd, 404, "text/plain", "not found");
                else respond(fd, 200, contentTypeFor(rel), data);
                platform::netClose(fd);
                return;
            }

            // ---- 单个技能详情（界面预览用）----
            if (req.method == "GET" && req.path == "/api/skill") {
                std::string name;
                const auto q = req.query.find("name=");
                if (q != std::string::npos) name = req.query.substr(q + 5);
                std::lock_guard<std::mutex> lock(bot_mutex);
                const Skill* sk = bot.skills().find(name);
                if (sk == nullptr) {
                    respondJson(fd, 404, {{"error", "没有这个技能: " + name}});
                } else {
                    respondJson(fd, 200,
                                {{"name", sk->name},
                                 {"description", sk->description},
                                 {"path", sk->path},
                                 {"body", sk->body}});
                }
                ::close(fd);
                return;
            }

            // ---- 检查更新 ----
            if (req.method == "GET" && req.path == "/api/update") {
                UpdateConfig uc;
                const auto info = checkForUpdate(uc, kVersion);
                respondJson(fd, 200, info.toJson());
                ::close(fd);
                return;
            }

            // ---- 人格：切换 / 新增改 / 删除 ----
            if (req.method == "POST" && req.path == "/api/persona") {
                const auto body = nlohmann::json::parse(req.body, nullptr, false);
                if (!body.is_object()) {
                    respondJson(fd, 400, {{"error", "请求体必须是 JSON"}});
                    platform::netClose(fd);
                    return;
                }
                std::lock_guard<std::mutex> lock(bot_mutex);
                const std::string action = body.value("action", std::string("switch"));
                std::string err;
                bool ok = false;
                if (action == "switch") {
                    ok = bot.setPersona(body.value("name", std::string()), &err);
                } else if (action == "save") {
                    Persona p;
                    p.name = body.value("name", std::string());
                    p.description = body.value("description", std::string());
                    p.system_prompt = body.value("system_prompt", std::string());
                    // 改名：先把旧的建出来再换名（界面用 old_name 表示原地重命名）
                    const std::string old_name = body.value("old_name", std::string());
                    ok = bot.upsertPersona(p, &err);
                    if (ok && !old_name.empty() && old_name != p.name &&
                        findPersona(bot.personas(), old_name) != nullptr) {
                        bool was_active = (bot.activePersona() == old_name);
                        bot.deletePersona(old_name, nullptr);
                        if (was_active) bot.setPersona(p.name, nullptr);
                    }
                } else if (action == "delete") {
                    ok = bot.deletePersona(body.value("name", std::string()), &err);
                } else {
                    err = "未知 action：" + action;
                }
                if (ok) {
                    // 落盘，重启后人格还在
                    std::string serr;
                    const bool saved = savePersonas(cfg_.config_path, bot.personas(),
                                                    bot.activePersona(), &serr);
                    nlohmann::json resp = {{"ok", true}, {"saved", saved},
                                           {"persona", bot.activePersona()}};
                    if (!saved) resp["warning"] = serr;
                    respondJson(fd, 200, resp);
                } else {
                    respondJson(fd, 400, {{"ok", false}, {"error", err}});
                }
                platform::netClose(fd);
                return;
            }

            // ---- 健康检查 ----
            if (req.method == "GET" && req.path == "/api/health") {
                std::lock_guard<std::mutex> lock(bot_mutex);
                const auto up = std::chrono::duration_cast<std::chrono::seconds>(
                                    std::chrono::steady_clock::now() - g_started)
                                    .count();
                respondJson(fd, 200,
                            {{"ok", true},
                             {"version", kVersion},
                             {"permission", toString(bot.permissionPreset())},
                             {"uptime_sec", up},
                             {"port", cfg_.port},
                             {"provider", bot.options().active_provider},
                             {"model", bot.options().llm.model},
                             {"base_url", bot.options().llm.base_url},
                             {"has_api_key", !bot.options().llm.api_key.empty()},
                             {"log_path", g_log_path}});
                platform::netClose(fd);
                return;
            }

            // ---- 最近日志（界面里查看出错原因）----
            if (req.method == "GET" && req.path == "/api/logs") {
                int want = 200;
                const auto q = req.query.find("n=");
                if (q != std::string::npos) {
                    try {
                        want = std::clamp(std::stoi(req.query.substr(q + 2)), 10, 2000);
                    } catch (...) {
                    }
                }
                std::vector<std::string> lines;
                {
                    std::ifstream in(g_log_path);
                    std::string line;
                    while (std::getline(in, line)) {
                        lines.push_back(line);
                        if (lines.size() > 4000) lines.erase(lines.begin());
                    }
                }
                const int from = std::max(0, static_cast<int>(lines.size()) - want);
                std::string text;
                for (int i = from; i < static_cast<int>(lines.size()); ++i) text += lines[i] + "\n";
                respondJson(fd, 200, {{"path", g_log_path}, {"lines", text},
                                      {"count", static_cast<int>(lines.size()) - from}});
                platform::netClose(fd);
                return;
            }

            // ---- 当前会话历史（刷新页面后重放）----
            if (req.method == "GET" && req.path == "/api/history") {
                std::lock_guard<std::mutex> lock(bot_mutex);
                respondJson(fd, 200,
                            {{"id", current_session_id},
                             {"messages", stripInlineImages(bot.history())},
                             {"plan", bot.plan().toJson()},
                             {"plan_render", bot.plan().render()},
                             {"provider", bot.options().active_provider},
                             {"model", bot.options().llm.model},
                             {"usage",
                              {{"prompt", bot.totalPromptTokens()},
                               {"completion", bot.totalCompletionTokens()}}}});
                platform::netClose(fd);
                return;
            }

            // ---- 会话列表 ----
            if (req.method == "GET" && req.path == "/api/sessions") {
                nlohmann::json list = nlohmann::json::array();
                std::error_code ec;
                for (const auto& entry : fs::directory_iterator(session_dir, ec)) {
                    if (!entry.is_regular_file() || entry.path().extension() != ".json") continue;
                    std::ifstream in(entry.path());
                    const auto j = nlohmann::json::parse(in, nullptr, false);
                    if (j.is_discarded()) continue;
                    nlohmann::json item = nlohmann::json::object();
                    item["id"] = j.value("id", entry.path().stem().string());
                    item["title"] = j.value("title", std::string("未命名会话"));
                    item["updated"] = j.value("updated", 0LL);
                    item["messages"] = (j.contains("messages") && j["messages"].is_array())
                                           ? static_cast<int>(j["messages"].size())
                                           : 0;
                    list.push_back(item);
                }
                std::sort(list.begin(), list.end(),
                          [](const nlohmann::json& a, const nlohmann::json& b) {
                              return a.value("updated", 0) > b.value("updated", 0);
                          });
                if (list.size() > 100) {
                    nlohmann::json trimmed = nlohmann::json::array();
                    for (int i = 0; i < 100; ++i) trimmed.push_back(list[i]);
                    list = trimmed;
                }
                respondJson(fd, 200, {{"current", current_session_id}, {"sessions", list}});
                platform::netClose(fd);
                return;
            }

            // ---- 打开历史会话 ----
            if (req.method == "POST" && req.path == "/api/session/open") {
                const auto body = nlohmann::json::parse(req.body, nullptr, false);
                const std::string id = body.is_object() ? body.value("id", "") : "";
                std::lock_guard<std::mutex> lock(bot_mutex);
                std::string loadErr;
                if (loadSession(id, &loadErr)) {
                    respondJson(fd, 200, {{"ok", true}, {"id", id},
                                          {"messages", stripInlineImages(bot.history())},
                                          {"plan", bot.plan().toJson()}});
                } else {
                    respondJson(fd, 404, {{"ok", false}, {"error", loadErr}});
                }
                platform::netClose(fd);
                return;
            }

            // ---- 新建会话 ----
            if (req.method == "POST" && req.path == "/api/session/new") {
                std::lock_guard<std::mutex> lock(bot_mutex);
                const auto now = std::chrono::system_clock::now();
                const std::time_t t = std::chrono::system_clock::to_time_t(now);
                std::tm tm{};
                platform::localTime(t, &tm);
                char buf[32];
                std::strftime(buf, sizeof(buf), "%Y%m%d-%H%M%S", &tm);
                current_session_id = std::string(buf) + "-" + std::to_string(t % 1000);
                bot.reset();
                bot.mutablePlan().clear();
                bot.resetUsage();
                respondJson(fd, 200, {{"ok", true}, {"id", current_session_id}});
                platform::netClose(fd);
                return;
            }

            // ---- 配置信息 ----
            if (req.method == "GET" && req.path == "/api/config") {
                std::lock_guard<std::mutex> lock(bot_mutex);
                nlohmann::json providers = nlohmann::json::array();
                for (const auto& kv : bot.options().providers) {
                    providers.push_back({{"name", kv.first},
                                         {"base_url", kv.second.base_url},
                                         {"model", kv.second.model},
                                         {"has_api_key", !kv.second.api_key.empty()}});
                }
                respondJson(fd, 200,
                            {{"version", kVersion},
                             {"permission", toString(bot.permissionPreset())},
                             {"port", cfg_.port},
                             {"log_path", g_log_path},
                             {"provider", bot.options().active_provider},
                             {"model", bot.options().llm.model},
                             {"base_url", bot.options().llm.base_url},
                             {"path", bot.options().llm.path},
                             {"has_api_key", !bot.options().llm.api_key.empty()},
                             {"providers", providers},
                             {"system_prompt", bot.options().system_prompt},
                             {"temperature", bot.options().llm.temperature},
                             {"max_tokens", bot.options().llm.max_tokens},
                             {"stream", bot.options().llm.stream},
                             {"search",
                              {{"provider", toString(bot.options().search.provider)},
                               {"max_results", bot.options().search.max_results}}},
                             {"max_tool_rounds", bot.options().max_tool_rounds},
                             {"thinking", bot.options().llm.thinking},
                             {"reasoning_effort", bot.options().llm.reasoning_effort},
                             {"persona", bot.activePersona()},
                             {"personas", [&bot] {
                                  nlohmann::json arr = nlohmann::json::array();
                                  for (const auto& p : bot.personas()) {
                                      arr.push_back({{"name", p.name},
                                                     {"description", p.description},
                                                     {"system_prompt", p.system_prompt}});
                                  }
                                  return arr;
                              }()},
                             {"sandbox",
                              {{"mode", toString(bot.sandbox().mode)},
                               {"allow_network", bot.sandbox().allow_network},
                               {"supported", probeSandbox().supported},
                               {"abi", probeSandbox().abi},
                               {"reason", probeSandbox().reason},
                               {"writable", defaultWritablePaths(bot.options().workspace_root)}}},
                             {"permissions",
                              {{"write", bot.options().enable_write_tool},
                               {"shell", bot.options().enable_shell_tool},
                               {"plan", bot.options().enable_plan_tool}}},
                             {"workspace", fs::current_path().string()},
                             {"tools", bot.tools().names()},
                             {"skills", [&] {
                                  nlohmann::json arr = nlohmann::json::array();
                                  for (const auto& sk : bot.skills().all()) {
                                      arr.push_back({{"name", sk.name},
                                                     {"description", sk.description}});
                                  }
                                  return arr;
                              }()},
                             {"mcp", [&] {
                                  nlohmann::json arr = nlohmann::json::array();
                                  for (const auto& st : bot.mcpStatus()) {
                                      arr.push_back({{"name", st.name},
                                                     {"ok", st.ok},
                                                     {"error", st.error},
                                                     {"tools", st.tool_count}});
                                  }
                                  return arr;
                              }()},
                             {"plan", bot.plan().toJson()},
                             {"plan_render", bot.plan().render()},
                             {"usage",
                              {{"prompt", bot.totalPromptTokens()},
                               {"completion", bot.totalCompletionTokens()}}},
                             {"history_size", bot.history().size()}});
                platform::netClose(fd);
                return;
            }

            // ---- 切换服务商 ----
            if (req.method == "POST" && req.path == "/api/provider") {
                std::lock_guard<std::mutex> lock(bot_mutex);
                const auto body = nlohmann::json::parse(req.body, nullptr, false);
                const std::string name = body.is_object() ? body.value("provider", "") : "";
                const bool ok = bot.useProviderChecked(name);
                respondJson(fd, ok ? 200 : 400,
                            {{"ok", ok},
                             {"provider", bot.options().active_provider},
                             {"model", bot.options().llm.model}});
                platform::netClose(fd);
                return;
            }

            // ---- 运行期设置 ----
            if (req.method == "POST" && req.path == "/api/settings") {
                const auto body = nlohmann::json::parse(req.body, nullptr, false);
                if (!body.is_object()) {
                    respondJson(fd, 400, {{"error", "请求体必须是 JSON"}});
                    platform::netClose(fd);
                    return;
                }
                std::lock_guard<std::mutex> lock(bot_mutex);
                std::vector<std::string> applied;
                std::vector<std::string> rejected;

                // 自定义 OpenAI 兼容端点（手填 base_url）
                if (body.contains("base_url") && body["base_url"].is_string() &&
                    !body["base_url"].get<std::string>().empty()) {
                    LlmConfig profile = bot.options().llm;   // 继承当前温度/输出上限
                    profile.base_url = body["base_url"].get<std::string>();
                    if (body.contains("api_key") && body["api_key"].is_string() &&
                        !body["api_key"].get<std::string>().empty()) {
                        profile.api_key = body["api_key"].get<std::string>();
                    }
                    if (body.contains("path") && body["path"].is_string() &&
                        !body["path"].get<std::string>().empty()) {
                        profile.path = body["path"].get<std::string>();
                    }
                    if (body.contains("model") && body["model"].is_string() &&
                        !body["model"].get<std::string>().empty()) {
                        profile.model = body["model"].get<std::string>();
                    }
                    const std::string name =
                        body.value("name", std::string("custom"));
                    if (bot.useCustomEndpoint(profile, name)) {
                        applied.push_back("base_url");
                    } else {
                        rejected.push_back("base_url(无效)");
                    }
                }

                if (body.contains("model") && body["model"].is_string()) {
                    const std::string model = body["model"].get<std::string>();
                    if (!model.empty()) {
                        bot.setModel(model);
                        applied.push_back("model");
                    }
                }
                if (body.contains("provider") && body["provider"].is_string()) {
                    const std::string name = body["provider"].get<std::string>();
                    if (!name.empty()) {
                        if (bot.useProviderChecked(name)) applied.push_back("provider");
                        else rejected.push_back("provider(未知服务商)");
                    }
                }
                double temperature = bot.options().llm.temperature;
                int maxTokens = bot.options().llm.max_tokens;
                bool samplingChanged = false;
                if (body.contains("temperature") && body["temperature"].is_number()) {
                    temperature = std::clamp(body["temperature"].get<double>(), 0.0, 2.0);
                    samplingChanged = true;
                }
                if (body.contains("max_tokens") && body["max_tokens"].is_number()) {
                    maxTokens = std::clamp(body["max_tokens"].get<int>(), 64, 200000);
                    samplingChanged = true;
                }
                if (samplingChanged) {
                    bot.setSampling(temperature, maxTokens);
                    applied.push_back("sampling");
                }
                if (body.contains("thinking") || body.contains("reasoning_effort")) {
                    std::string mode = bot.options().llm.thinking;
                    std::string effort = bot.options().llm.reasoning_effort;
                    if (body.contains("thinking") && body["thinking"].is_string()) {
                        mode = body["thinking"].get<std::string>();
                    }
                    if (body.contains("reasoning_effort") &&
                        body["reasoning_effort"].is_string()) {
                        effort = body["reasoning_effort"].get<std::string>();
                    }
                    bot.setThinking(mode, effort);
                    applied.push_back("thinking");
                }
                if (body.contains("permission") && body["permission"].is_string()) {
                    bot.setPermissionPreset(
                        permissionPresetFromString(body["permission"].get<std::string>()));
                    applied.push_back("permission");
                }
                if (body.contains("persona") && body["persona"].is_string()) {
                    std::string perr;
                    if (bot.setPersona(body["persona"].get<std::string>(), &perr)) {
                        applied.push_back("persona");
                        savePersonas(cfg_.config_path, bot.personas(), bot.activePersona(), nullptr);
                    } else {
                        rejected.push_back("persona(" + perr + ")");
                    }
                }
                if ((body.contains("sandbox") && body["sandbox"].is_string()) ||
                    (body.contains("sandbox_network") && body["sandbox_network"].is_boolean())) {
                    SandboxConfig sbx = bot.sandbox();
                    if (body.contains("sandbox") && body["sandbox"].is_string()) {
                        sbx.mode = sandboxModeFromString(body["sandbox"].get<std::string>());
                    }
                    if (body.contains("sandbox_network") && body["sandbox_network"].is_boolean()) {
                        sbx.allow_network = body["sandbox_network"].get<bool>();
                    }
                    bot.setSandbox(sbx);
                    applied.push_back("sandbox");
                }
                if (body.contains("stream") && body["stream"].is_boolean()) {
                    bot.setStreamEnabled(body["stream"].get<bool>());
                    applied.push_back("stream");
                }
                if (body.contains("system_prompt") && body["system_prompt"].is_string()) {
                    const std::string prompt = body["system_prompt"].get<std::string>();
                    if (!prompt.empty()) {
                        bot.setSystemPrompt(prompt);
                        applied.push_back("system_prompt");
                    }
                }
                if (body.contains("search_provider") && body["search_provider"].is_string()) {
                    SearchConfig sc = bot.options().search;
                    sc.provider =
                        providerFromString(body["search_provider"].get<std::string>());
                    if (body.contains("search_max_results") &&
                        body["search_max_results"].is_number()) {
                        sc.max_results =
                            std::clamp(body["search_max_results"].get<int>(), 1, 20);
                    }
                    bot.setSearchConfig(sc);
                    applied.push_back("search");
                } else if (body.contains("search_max_results") &&
                           body["search_max_results"].is_number()) {
                    SearchConfig sc = bot.options().search;
                    sc.max_results = std::clamp(body["search_max_results"].get<int>(), 1, 20);
                    bot.setSearchConfig(sc);
                    applied.push_back("search");
                }

                respondJson(fd, rejected.empty() ? 200 : 400,
                            {{"ok", rejected.empty()},
                             {"applied", applied},
                             {"rejected", rejected},
                             {"model", bot.options().llm.model},
                             {"base_url", bot.options().llm.base_url},
                             {"path", bot.options().llm.path},
                             {"has_api_key", !bot.options().llm.api_key.empty()},
                             {"provider", bot.options().active_provider},
                             {"temperature", bot.options().llm.temperature},
                             {"max_tokens", bot.options().llm.max_tokens},
                             {"stream", bot.options().llm.stream}});
                platform::netClose(fd);
                return;
            }

            // ---- 端点连通性测试 ----
            if (req.method == "POST" && req.path == "/api/test") {
                const auto body = nlohmann::json::parse(req.body, nullptr, false);
                if (!body.is_object()) {
                    respondJson(fd, 400, {{"error", "请求体必须是 JSON"}});
                    platform::netClose(fd);
                    return;
                }
                std::string base = body.value("base_url", std::string());
                if (base.empty()) {
                    std::lock_guard<std::mutex> lock(bot_mutex);
                    base = bot.options().llm.base_url;
                }
                while (!base.empty() && base.back() == '/') base.pop_back();
                std::string key = body.value("api_key", std::string());
                if (key.empty()) {
                    std::lock_guard<std::mutex> lock(bot_mutex);
                    key = bot.options().llm.api_key;
                }

                HttpClient http;
                std::vector<std::string> headers = {"Accept: application/json"};
                if (!key.empty()) headers.push_back("Authorization: Bearer " + key);
                const auto res = http.get(base + "/models", headers, 20);

                if (!res.error.empty()) {
                    respondJson(fd, 200, {{"ok", false}, {"status", 0},
                                          {"url", base + "/models"},
                                          {"message", "连接失败: " + res.error}});
                } else if (res.ok()) {
                    respondJson(fd, 200, {{"ok", true}, {"status", res.status},
                                          {"url", base + "/models"},
                                          {"message", "可用 ✓"}});
                } else {
                    respondJson(fd, 200,
                                {{"ok", false}, {"status", res.status},
                                 {"url", base + "/models"},
                                 {"message", "HTTP " + std::to_string(res.status) + "：" +
                                                 truncateUtf8(res.body, 200)}});
                }
                platform::netClose(fd);
                return;
            }

            // ---- 清空会话 / 计划 ----
            if (req.method == "POST" && req.path == "/api/reset") {
                std::lock_guard<std::mutex> lock(bot_mutex);
                bot.reset();
                bot.mutablePlan().clear();
                bot.resetUsage();
                respondJson(fd, 200, {{"ok", true}});
                platform::netClose(fd);
                return;
            }

            // ---- 对话（SSE 流式） ----
            if (req.method == "POST" && req.path == "/api/chat") {
                const auto body = nlohmann::json::parse(req.body, nullptr, false);
                if (!body.is_object()) {
                    respondJson(fd, 400, {{"error", "请求体必须是 JSON"}});
                    platform::netClose(fd);
                    return;
                }
                const std::string message = body.value("message", "");
                if (message.empty()) {
                    respondJson(fd, 400, {{"error", "message 不能为空"}});
                    platform::netClose(fd);
                    return;
                }

                std::vector<std::string> images;
                if (body.contains("images") && body["images"].is_array()) {
                    for (const auto& i : body["images"]) {
                        if (i.is_string()) images.push_back(i.get<std::string>());
                    }
                }

                SseWriter sse(fd);
                if (!sse.open()) {
                    platform::netClose(fd);
                    return;
                }

                std::lock_guard<std::mutex> lock(bot_mutex);
                bot.setToolObserver([&sse](const std::string& name, const std::string& args,
                                           const std::string& result) {
                    sse.event("tool", {{"name", name}, {"args", args},
                                       {"result", result.size() > 4000
                                                      ? truncateUtf8(result, 4000) + "\n...[截断]"
                                                      : result}});
                });

                const auto delta = [&sse](const std::string& text) {
                    sse.event("delta", {{"text", text}});
                };
                const auto onReasoning = [&sse](const std::string& text) {
                    sse.event("reasoning", {{"text", text}});
                };
                // 工具调用生成中：推 tool_delta 事件（限流 150ms，避免刷屏）
                auto last_tool_push = std::make_shared<std::chrono::steady_clock::time_point>(
                    std::chrono::steady_clock::now() - std::chrono::seconds(1));
                const auto onToolDelta = [&sse, last_tool_push](int index, const std::string& name,
                                                                const std::string& argsSoFar) {
                    const auto now = std::chrono::steady_clock::now();
                    if (now - *last_tool_push < std::chrono::milliseconds(150)) return;
                    *last_tool_push = now;
                    sse.event("tool_delta", {{"index", index},
                                             {"name", name},
                                             {"bytes", argsSoFar.size()}});
                };

                const TurnResult r =
                    bot.runDetailed(message, delta, images, onReasoning, onToolDelta);

                bot.setToolObserver(nullptr);
                // 用首条用户消息当标题，落盘当前会话（供历史列表与恢复）
                {
                    std::string title;
                    for (const auto& m : bot.history()) {
                        if (m.value("role", "") == "user") {
                            title = m.contains("content") && m["content"].is_string()
                                        ? m["content"].get<std::string>()
                                        : "";
                            if (title.size() > 40) title = truncateUtf8(title, 40) + "…";
                            break;
                        }
                    }
                    saveSession(title);
                }
                sse.event("plan", {{"plan", bot.plan().toJson()},
                                   {"render", bot.plan().render()}});
                if (r.ok) {
                    sse.event("done", {{"text", r.text},
                                       {"reasoning", r.reasoning},
                                       {"prompt_tokens", r.prompt_tokens},
                                       {"completion_tokens", r.completion_tokens},
                                       {"trimmed", r.trimmed_messages},
                                       {"total_prompt", bot.totalPromptTokens()},
                                       {"total_completion", bot.totalCompletionTokens()}});
                } else {
                    const auto detail = describeError(r.error);
                    sse.event("error", {{"error", r.error},
                                        {"kind", detail["kind"]},
                                        {"hint", detail["hint"]},
                                        {"status", detail["status"]}});
                    logError("对话失败 kind=" + detail["kind"].get<std::string>() + " " +
                             r.error.substr(0, 400));
                }
                platform::netClose(fd);
                return;
            }

            respondJson(fd, 404, {{"error", "未知接口: " + req.path}});
            platform::netClose(fd);
          } catch (const std::exception& e) {
            logError(std::string("请求处理异常: ") + e.what());
            respondJson(fd, 500, {{"error", std::string("服务内部错误: ") + e.what()}});
            platform::netClose(fd);
          } catch (...) {
            logError("请求处理异常: 未知错误");
            respondJson(fd, 500, {{"error", "服务内部错误（未知异常）"}});
            platform::netClose(fd);
          }
        }).detach();
    }

    stop();
}

}  // namespace agent
