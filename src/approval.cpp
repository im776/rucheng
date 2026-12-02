#include "agent/approval.hpp"
#include "agent/platform.hpp"

#include <cctype>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <stdexcept>

#include <nlohmann/json.hpp>

namespace fs = std::filesystem;

namespace agent {
namespace {

std::string toLower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

std::string toString(Privilege p) {
    switch (p) {
        case Privilege::Low: return "low";
        case Privilege::Medium: return "medium";
        case Privilege::High: return "high";
        case Privilege::Blocked: return "blocked";
    }
    return "unknown";
}

Privilege privilegeFromString(const std::string& s) {
    const std::string v = toLower(s);
    if (v == "low" || v == "read" || v == "readonly") return Privilege::Low;
    if (v == "medium" || v == "mid" || v == "write") return Privilege::Medium;
    if (v == "high" || v == "strict") return Privilege::High;
    return Privilege::Blocked;  // 认不出来就按最严格处理
}

bool needsSelfConfirm(Privilege p) { return p == Privilege::Medium || p == Privilege::High; }

bool needsUserAuth(Privilege p) { return p == Privilege::High; }

bool isHiddenPath(const std::string& path) {
    if (path.empty()) return false;
    // 按 / 切分，任一非 . / .. 的分量以 '.' 开头即视为隐藏
    std::string cur;
    auto check = [](const std::string& seg) {
        return seg.size() > 1 && seg[0] == '.' && seg != "..";
    };
    for (char c : path) {
        if (c == '/' || c == '\\') {
            if (check(cur)) return true;
            cur.clear();
        } else {
            cur += c;
        }
    }
    return check(cur);
}

std::string truncateUtf8(const std::string& s, std::size_t max_bytes) {
    if (s.size() <= max_bytes) return s;
    std::size_t cut = max_bytes;
    while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;
    return s.substr(0, cut);
}

std::string resolveWorkspacePath(const std::string& root, const std::string& path) {
    if (path.empty()) throw std::runtime_error("路径为空");
    const fs::path base = fs::weakly_canonical(root);
    const fs::path target = fs::weakly_canonical(base / path);
    const auto rel = target.lexically_relative(base);
    if (rel.empty() || rel.native().rfind("..", 0) == 0) {
        throw std::runtime_error("路径越界，拒绝访问: " + path);
    }
    return target.string();
}

void appendAudit(const std::string& path, const std::string& action, const std::string& target,
                 Privilege level, const std::string& decision, const std::string& detail,
                 int exit_code) {
    if (path.empty()) return;

    std::time_t t = std::time(nullptr);
    std::tm tm{};
    platform::localTime(t, &tm);
    char ts[32];
    std::strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%S", &tm);

    nlohmann::json line = {{"time", ts},
                           {"action", action},
                           {"target", target},
                           {"level", toString(level)},
                           {"decision", decision},
                           {"detail", detail},
                           {"exit_code", exit_code}};

    std::ofstream out(path, std::ios::app);
    if (out) out << line.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) << "\n";
}

}  // namespace agent
