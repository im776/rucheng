#include "agent/sandbox.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>

#if defined(__linux__) && !defined(_WIN32)
#include <fcntl.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#include "agent/platform.hpp"

namespace agent {

std::string toString(SandboxMode mode) {
    switch (mode) {
        case SandboxMode::Off: return "off";
        case SandboxMode::Strict: return "strict";
        case SandboxMode::Auto:
        default: return "auto";
    }
}

SandboxMode sandboxModeFromString(const std::string& s, SandboxMode fallback) {
    if (s == "off" || s == "none" || s == "false" || s == "0") return SandboxMode::Off;
    if (s == "auto" || s == "on" || s == "true" || s == "1") return SandboxMode::Auto;
    if (s == "strict" || s == "force" || s == "required") return SandboxMode::Strict;
    return fallback;
}

nlohmann::json SandboxConfig::toJson() const {
    return {{"mode", toString(mode)},
            {"allow_network", allow_network},
            {"extra_writable", extra_writable}};
}

SandboxConfig SandboxConfig::fromJson(const nlohmann::json& j) {
    SandboxConfig c;
    if (j.is_string()) {  // 允许 "sandbox": "auto"
        c.mode = sandboxModeFromString(j.get<std::string>());
        return c;
    }
    if (!j.is_object()) return c;
    if (j.contains("mode") && j["mode"].is_string()) {
        c.mode = sandboxModeFromString(j["mode"].get<std::string>());
    } else if (j.contains("enabled") && j["enabled"].is_boolean()) {
        // 兼容布尔写法："enabled": true → auto，false → off
        c.mode = j["enabled"].get<bool>() ? SandboxMode::Auto : SandboxMode::Off;
    }
    c.allow_network = j.value("allow_network", c.allow_network);
    if (j.contains("extra_writable") && j["extra_writable"].is_array()) {
        for (const auto& v : j["extra_writable"]) {
            if (v.is_string() && !v.get<std::string>().empty()) {
                c.extra_writable.push_back(v.get<std::string>());
            }
        }
    }
    return c;
}

nlohmann::json SandboxStatus::toJson() const {
    return {{"supported", supported}, {"abi", abi}, {"reason", reason}};
}

#if defined(__linux__) && !defined(_WIN32)

namespace {

// ---- Landlock 原始系统调用（头文件版本太老时也能用）----
#ifndef __NR_landlock_create_ruleset
#define __NR_landlock_create_ruleset 444
#endif
#ifndef __NR_landlock_add_rule
#define __NR_landlock_add_rule 445
#endif
#ifndef __NR_landlock_restrict_self
#define __NR_landlock_restrict_self 446
#endif

constexpr int kCreateRulesetVersion = 1 << 0;  // LANDLOCK_CREATE_RULESET_VERSION
constexpr int kRulePathBeneath = 1;            // LANDLOCK_RULE_PATH_BENEATH

// struct landlock_ruleset_attr
struct RulesetAttr {
    unsigned long long handled_access_fs;
    unsigned long long handled_access_net;  // ABI >= 4 才有意义
};

// struct landlock_path_beneath_attr（packed）
struct PathBeneathAttr {
    unsigned long long allowed_access;
    int parent_fd;
} __attribute__((packed));

// fs 权限位
constexpr unsigned long long kExecute = 1ULL << 0;
constexpr unsigned long long kWriteFile = 1ULL << 1;
constexpr unsigned long long kReadFile = 1ULL << 2;
constexpr unsigned long long kReadDir = 1ULL << 3;
constexpr unsigned long long kRemoveDir = 1ULL << 4;
constexpr unsigned long long kRemoveFile = 1ULL << 5;
constexpr unsigned long long kMakeChar = 1ULL << 6;
constexpr unsigned long long kMakeDir = 1ULL << 7;
constexpr unsigned long long kMakeReg = 1ULL << 8;
constexpr unsigned long long kMakeSock = 1ULL << 9;
constexpr unsigned long long kMakeFifo = 1ULL << 10;
constexpr unsigned long long kMakeBlock = 1ULL << 11;
constexpr unsigned long long kMakeSym = 1ULL << 12;
constexpr unsigned long long kRefer = 1ULL << 13;     // ABI >= 2
constexpr unsigned long long kTruncate = 1ULL << 14;  // ABI >= 3

// net 权限位（ABI >= 4）
constexpr unsigned long long kBindTcp = 1ULL << 0;
constexpr unsigned long long kConnectTcp = 1ULL << 1;

int llAbi() {
    const long v = ::syscall(__NR_landlock_create_ruleset, nullptr, 0,
                             static_cast<long>(kCreateRulesetVersion));
    return v < 0 ? 0 : static_cast<int>(v);
}

unsigned long long dirWriteRights(int abi) {
    unsigned long long r = kWriteFile | kRemoveDir | kRemoveFile | kMakeChar | kMakeDir |
                           kMakeReg | kMakeSock | kMakeFifo | kMakeBlock | kMakeSym;
    if (abi >= 2) r |= kRefer;
    if (abi >= 3) r |= kTruncate;
    return r;
}

unsigned long long fileWriteRights(int abi) {
    unsigned long long r = kWriteFile;
    if (abi >= 3) r |= kTruncate;
    return r;
}

bool addPathRule(int ruleset_fd, const std::string& path, unsigned long long rights,
                 bool must_be_file) {
    const int fd = ::open(path.c_str(), O_PATH | O_CLOEXEC);
    if (fd < 0) return false;
    bool ok = true;
    if (must_be_file) {
        // 文件规则只给写权限位
        rights &= ~(kRemoveDir | kRemoveFile | kMakeChar | kMakeDir | kMakeReg | kMakeSock |
                    kMakeFifo | kMakeBlock | kMakeSym | kRefer);
    }
    PathBeneathAttr attr{};
    attr.allowed_access = rights;  // 调用方已按 ABI 裁剪
    attr.parent_fd = fd;
    if (::syscall(__NR_landlock_add_rule, ruleset_fd, kRulePathBeneath, &attr, 0) != 0) ok = false;
    ::close(fd);
    return ok;
}

}  // namespace

SandboxStatus probeSandbox() {
    SandboxStatus st;
    const int abi = llAbi();
    if (abi <= 0) {
        st.supported = false;
        st.reason = "内核未启用 Landlock（需要 Linux 5.13+ 且未在启动参数里关掉）";
        return st;
    }
    st.supported = true;
    st.abi = abi;
    st.reason = "Landlock ABI v" + std::to_string(abi);
    if (abi < 2) st.reason += "（不支持跨目录重命名限制）";
    if (abi < 3) st.reason += "（不支持截断限制）";
    if (abi < 4) st.reason += "（不支持禁止联网）";
    return st;
}

std::vector<std::string> defaultWritablePaths(const std::string& workspace) {
    std::vector<std::string> paths;
    if (!workspace.empty()) paths.push_back(workspace);
    for (const char* p : {"/tmp", "/var/tmp", "/dev/shm"}) paths.emplace_back(p);
    const std::string home = platform::homeDir();
    if (!home.empty()) {
        for (const char* sub : {"/.cache", "/.npm", "/.cargo", "/.rustup", "/.gradle", "/.m2",
                                "/go/pkg", "/.local/share"}) {
            paths.push_back(home + sub);
        }
    }
    if (const char* tmpdir = std::getenv("TMPDIR"); tmpdir && *tmpdir) paths.emplace_back(tmpdir);
    return paths;
}

bool applySandbox(const SandboxConfig& cfg, const std::string& workspace, std::string* error) {
    if (cfg.mode == SandboxMode::Off) return true;

    const int abi = llAbi();
    if (abi <= 0) {
        if (error) *error = probeSandbox().reason;
        return false;
    }

    const unsigned long long rights = dirWriteRights(abi);
    const bool deny_net = !cfg.allow_network && abi >= 4;

    RulesetAttr attr{};
    attr.handled_access_fs = rights;
    attr.handled_access_net = deny_net ? (kBindTcp | kConnectTcp) : 0ULL;
    // 只用当前 ABI 认识的字段长度，老内核不会因为多余字节报错
    const std::size_t attr_size = (abi >= 4) ? sizeof(RulesetAttr) : sizeof(unsigned long long);

    const int ruleset_fd =
        static_cast<int>(::syscall(__NR_landlock_create_ruleset, &attr, attr_size, 0));
    if (ruleset_fd < 0) {
        if (error) {
            *error = std::string("创建 Landlock 规则集失败: ") + std::strerror(errno) +
                     "（root 之外的进程需要内核支持 unprivileged Landlock）";
        }
        return false;
    }

    std::vector<std::string> paths = defaultWritablePaths(workspace);
    for (const auto& p : cfg.extra_writable) paths.push_back(p);

    int added = 0;
    for (const auto& p : paths) {
        if (addPathRule(ruleset_fd, p, rights, false)) ++added;
    }
    // 命令行里常见的 2>/dev/null 也要能写
    for (const char* dev : {"/dev/null", "/dev/zero", "/dev/tty"}) {
        addPathRule(ruleset_fd, dev, fileWriteRights(abi), true);
    }

    if (added == 0) {
        ::close(ruleset_fd);
        if (error) *error = "没有可用的可写目录，放弃启用沙箱";
        return false;
    }

    if (::prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) {
        ::close(ruleset_fd);
        if (error) *error = std::string("设置 no_new_privs 失败: ") + std::strerror(errno);
        return false;
    }
    if (::syscall(__NR_landlock_restrict_self, ruleset_fd, 0) != 0) {
        ::close(ruleset_fd);
        if (error) *error = std::string("landlock_restrict_self 失败: ") + std::strerror(errno);
        return false;
    }
    ::close(ruleset_fd);
    return true;
}

#else  // 非 Linux

SandboxStatus probeSandbox() {
    SandboxStatus st;
    st.supported = false;
#if defined(__APPLE__)
    st.reason = "macOS 暂未接入沙箱（Landlock 只存在于 Linux）";
#elif defined(_WIN32)
    st.reason = "Windows 暂未接入沙箱（可后续接 AppContainer/Job 限制）";
#else
    st.reason = "当前平台暂未接入沙箱";
#endif
    return st;
}

std::vector<std::string> defaultWritablePaths(const std::string& workspace) {
    std::vector<std::string> paths;
    if (!workspace.empty()) paths.push_back(workspace);
    return paths;
}

bool applySandbox(const SandboxConfig& cfg, const std::string&, std::string* error) {
    if (cfg.mode == SandboxMode::Off) return true;
    if (error) *error = probeSandbox().reason;
    return false;
}

#endif

}  // namespace agent
