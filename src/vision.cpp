#include "agent/vision.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

namespace fs = std::filesystem;

namespace agent {
namespace {

constexpr size_t kMaxImageBytes = 8 * 1024 * 1024;  // 单张 8MB 上限

std::string toLower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

std::string base64Encode(const std::string& data) {
    static const char* kTable =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((data.size() + 2) / 3) * 4);
    size_t i = 0;
    const auto* p = reinterpret_cast<const unsigned char*>(data.data());
    for (; i + 2 < data.size(); i += 3) {
        const unsigned v = (p[i] << 16) | (p[i + 1] << 8) | p[i + 2];
        out += kTable[(v >> 18) & 0x3F];
        out += kTable[(v >> 12) & 0x3F];
        out += kTable[(v >> 6) & 0x3F];
        out += kTable[v & 0x3F];
    }
    if (i + 1 == data.size()) {
        const unsigned v = p[i] << 16;
        out += kTable[(v >> 18) & 0x3F];
        out += kTable[(v >> 12) & 0x3F];
        out += "==";
    } else if (i + 2 == data.size()) {
        const unsigned v = (p[i] << 16) | (p[i + 1] << 8);
        out += kTable[(v >> 18) & 0x3F];
        out += kTable[(v >> 12) & 0x3F];
        out += kTable[(v >> 6) & 0x3F];
        out += '=';
    }
    return out;
}

std::string guessMimeType(const std::string& path) {
    const std::string ext = toLower(fs::path(path).extension().string());
    if (ext == ".png") return "image/png";
    if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
    if (ext == ".webp") return "image/webp";
    if (ext == ".gif") return "image/gif";
    return "application/octet-stream";
}

nlohmann::json buildImagePart(const std::string& path, std::string* error) {
    if (error) error->clear();

    // 浏览器上传：直接是 data URL，无需读服务端文件
    if (path.rfind("data:", 0) == 0) {
        if (path.find(";base64,") == std::string::npos) {
            if (error) *error = "data URL 缺少 base64 编码";
            return nlohmann::json();
        }
        if (path.size() > kMaxImageBytes * 2) {
            if (error) *error = "图片过大（base64 后超过上限）";
            return nlohmann::json();
        }
        return nlohmann::json{{"type", "image_url"}, {"image_url", {{"url", path}}}};
    }
    // 远端图片地址
    if (path.rfind("http://", 0) == 0 || path.rfind("https://", 0) == 0) {
        return nlohmann::json{{"type", "image_url"}, {"image_url", {{"url", path}}}};
    }

    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    if (ec) {
        if (error) *error = "无法读取图片: " + path;
        return nlohmann::json();
    }
    if (size > kMaxImageBytes) {
        if (error) {
            *error = "图片过大（" + std::to_string(size / 1024) + " KB），上限 " +
                     std::to_string(kMaxImageBytes / 1024) + " KB: " + path;
        }
        return nlohmann::json();
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (error) *error = "无法打开图片: " + path;
        return nlohmann::json();
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string raw = ss.str();
    if (raw.empty()) {
        if (error) *error = "图片为空: " + path;
        return nlohmann::json();
    }
    const std::string mime = guessMimeType(path);
    return nlohmann::json{{"type", "image_url"},
                          {"image_url", {{"url", "data:" + mime + ";base64," + base64Encode(raw)}}}};
}

nlohmann::json buildUserContent(const std::string& text,
                                const std::vector<std::string>& image_paths,
                                std::vector<std::string>* errors) {
    if (image_paths.empty()) return nlohmann::json(text);

    nlohmann::json parts = nlohmann::json::array();
    if (!text.empty()) parts.push_back({{"type", "text"}, {"text", text}});
    int loaded = 0;
    for (const auto& path : image_paths) {
        std::string err;
        const auto part = buildImagePart(path, &err);
        if (part.is_null()) {
            if (errors) errors->push_back(err);
            continue;
        }
        parts.push_back(part);
        ++loaded;
    }
    // 一张图都没读成功时，退化为纯文本消息
    if (loaded == 0) return nlohmann::json(text);
    return parts;
}

std::string extractText(const nlohmann::json& content) {
    if (content.is_string()) return content.get<std::string>();
    if (!content.is_array()) return "";
    std::string out;
    for (const auto& part : content) {
        if (part.is_object() && part.value("type", "") == "text" && part.contains("text")) {
            if (!out.empty()) out += "\n";
            out += part["text"].get<std::string>();
        }
    }
    return out;
}

nlohmann::json stripInlineImages(const nlohmann::json& messages, size_t max_inline) {
    if (!messages.is_array()) return messages;
    nlohmann::json out = messages;
    for (auto& msg : out) {
        if (!msg.is_object() || !msg.contains("content")) continue;
        auto& content = msg["content"];
        if (!content.is_array()) continue;
        for (auto& part : content) {
            if (!part.is_object()) continue;
            if (part.value("type", "") != "image_url") continue;
            const std::string url = part.contains("image_url") && part["image_url"].is_object()
                                        ? part["image_url"].value("url", "")
                                        : std::string();
            if (url.size() <= max_inline) continue;
            part = nlohmann::json{{"type", "text"}, {"text", "[图片内容已省略]"}};
        }
    }
    return out;
}

}  // namespace agent
