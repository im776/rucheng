#include "agent/updater.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

#include "agent/http_client.hpp"
#include "agent/platform.hpp"

namespace fs = std::filesystem;

namespace agent {
namespace {

std::vector<int> parseVersion(const std::string& v) {
    std::vector<int> parts;
    std::string cur;
    for (char c : v) {
        if (c == '.') {
            parts.push_back(cur.empty() ? 0 : std::atoi(cur.c_str()));
            cur.clear();
        } else if (std::isdigit(static_cast<unsigned char>(c))) {
            cur += c;
        } else if (c == 'v' || c == 'V') {
            continue;  // 跳过前缀
        } else {
            break;  // 遇到 -beta 之类就停
        }
    }
    if (!cur.empty()) parts.push_back(std::atoi(cur.c_str()));
    return parts;
}

std::string currentPlatformAsset() {
#if defined(__APPLE__)
    return "macos";
#elif defined(_WIN32)
    return "windows";
#else
    return "linux-x86_64";
#endif
}

}  // namespace

int compareVersions(const std::string& a, const std::string& b) {
    const auto pa = parseVersion(a);
    const auto pb = parseVersion(b);
    const size_t n = std::max(pa.size(), pb.size());
    for (size_t i = 0; i < n; ++i) {
        const int va = i < pa.size() ? pa[i] : 0;
        const int vb = i < pb.size() ? pb[i] : 0;
        if (va != vb) return va > vb ? 1 : -1;
    }
    return 0;
}

nlohmann::json UpdateInfo::toJson() const {
    return {{"checked", checked},
            {"available", available},
            {"current", current},
            {"latest", latest},
            {"release_url", release_url},
            {"asset_url", asset_url},
            {"error", error}};
}

namespace {

// 当前可执行文件路径：Windows 用 GetModuleFileNameA，POSIX 读 /proc/self/exe（macOS 兜底 argv0）
fs::path selfExecutable() {
#ifdef _WIN32
    char buf[MAX_PATH * 4];
    const DWORD n = ::GetModuleFileNameA(nullptr, buf, static_cast<DWORD>(sizeof(buf)));
    if (n > 0 && n < sizeof(buf)) return fs::path(std::string(buf, n));
    return fs::path("rucheng.exe");
#else
    std::error_code ec;
    const fs::path self = fs::read_symlink("/proc/self/exe", ec);
    return ec ? fs::path("rucheng") : self;
#endif
}

}  // namespace

UpdateInfo checkForUpdate(const UpdateConfig& cfg, const std::string& current_version) {
    UpdateInfo info;
    info.current = current_version;
    if (!cfg.check) {
        info.error = "更新检查已关闭";
        return info;
    }

    HttpClient http;
    const std::string url = "https://api.github.com/repos/" + cfg.owner + "/" + cfg.repo +
                            "/releases/latest";
    const auto res = http.get(url, {"Accept: application/vnd.github+json",
                                    "User-Agent: rucheng-agent"},
                              cfg.timeout_sec);
    if (!res.error.empty()) {
        info.error = "网络错误: " + res.error;
        return info;
    }
    if (!res.ok()) {
        info.error = "HTTP " + std::to_string(res.status) + "（仓库可能没有 release）";
        return info;
    }
    const auto j = nlohmann::json::parse(res.body, nullptr, false);
    if (j.is_discarded()) {
        info.error = "响应不是合法 JSON";
        return info;
    }

    info.checked = true;
    std::string tag = j.value("tag_name", "");
    if (!tag.empty() && (tag[0] == 'v' || tag[0] == 'V')) tag.erase(0, 1);
    info.latest = tag;
    info.release_url = j.value("html_url", "");

    if (j.contains("assets") && j["assets"].is_array()) {
        const std::string want = currentPlatformAsset();
        for (const auto& a : j["assets"]) {
            if (!a.is_object()) continue;
            const std::string name = a.value("name", "");
            if (name.find(want) != std::string::npos) {
                info.asset_url = a.value("browser_download_url", "");
                break;
            }
        }
    }

    if (!info.latest.empty()) {
        info.available = compareVersions(info.latest, current_version) > 0;
    }
    return info;
}

bool downloadAndReplace(const UpdateInfo& info, std::string* message) {
    auto fail = [message](const std::string& why) {
        if (message) *message = why;
        return false;
    };
    if (!info.available) return fail("当前已是最新版本");
    if (info.asset_url.empty()) return fail("该 Release 没有当前平台的二进制，请手动下载");

    HttpClient http;
    const auto res = http.get(info.asset_url, {"User-Agent: rucheng-agent"}, 120);
    if (!res.error.empty()) return fail("下载失败: " + res.error);
    if (!res.ok()) return fail("下载失败: HTTP " + std::to_string(res.status));
    if (res.body.size() < 100 * 1024) {
        return fail("下载内容过小（" + std::to_string(res.body.size()) + " 字节），疑似不是可执行文件");
    }

    std::error_code ec;
    const fs::path target = selfExecutable();
    const fs::path tmp = target.string() + ".new";
    const fs::path bak = target.string() + ".bak";

    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return fail("无法写入临时文件: " + tmp.string());
        out.write(res.body.data(), static_cast<std::streamsize>(res.body.size()));
    }
    platform::makeExecutable(tmp.string());  // Windows 无执行位概念，内部是空操作

    fs::copy_file(target, bak, fs::copy_options::overwrite_existing, ec);
    fs::rename(tmp, target, ec);
    if (ec) return fail("替换失败: " + ec.message() + "（新文件已下载到 " + tmp.string() + "）");

    if (message) {
        *message = "已更新到 v" + info.latest + "（旧版本备份为 " + bak.string() + "），请重新启动";
    }
    return true;
}

}  // namespace agent
