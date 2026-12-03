#include "agent/shell.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <sstream>
#include <vector>

#include "agent/interrupt.hpp"
#include "agent/platform.hpp"
#include <map>
#include <cstdio>

namespace fs = std::filesystem;

extern char** environ;

namespace agent {
namespace {

std::string toLower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s) {
    const size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    const size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

// 只读命令
bool isReadOnlyCmd(const std::string& c) {
    static const char* kReadOnly[] = {
        "ls",   "ll",     "la",     "cat",   "head",  "tail", "wc",     "grep",
        "egrep", "fgrep", "rg",     "ag",    "find",  "file", "stat",   "du",
        "df",   "pwd",    "echo",   "printf", "date", "cal",  "whoami", "id",
        "groups", "uname", "uptime", "hostname", "nproc", "free", "which", "whereis",
        "type", "tree",   "diff",   "cmp",   "cut",   "sort", "uniq",   "tr",
        "nl",   "less",   "more",   "bat",   "jq",    "md5sum", "sha256sum",
        "realpath", "readlink", "basename", "dirname", "seq", "column", "rev",
        "ps",   "top",    "vmstat", "iostat", "lscpu", "lsblk", "env",
    };
    for (const char* r : kReadOnly) {
        if (c == r) return true;
    }
    return false;
}

// 联网命令
bool isNetworkCmd(const std::string& c) {
    static const char* kNet[] = {"curl", "wget",  "http",  "https", "ssh",  "scp",
                                 "sftp", "rsync", "nc",    "ncat",  "netcat", "ping",
                                 "traceroute", "dig", "nslookup", "host", "telnet",
                                 "ftp",  "pip",   "pip3",  "npm",   "pnpm", "yarn",
                                 "apt",  "apt-get", "dnf", "yum",   "brew"};
    for (const char* n : kNet) {
        if (c == n) return true;
    }
    return false;
}

// 写文件类命令
bool isWriteCmd(const std::string& c) {
    static const char* kWrite[] = {
        "touch", "mkdir", "rmdir",  "rm",    "cp",    "mv",     "ln",    "chmod",
        "chown", "chgrp", "tee",    "dd",    "truncate", "sed", "awk",   "perl",
        "tar",   "zip",   "unzip",  "gzip",  "gunzip", "patch", "install",
        "cmake", "make",  "ninja",  "gcc",   "g++",   "c++",    "cc",    "clang",
        "clang++", "cargo", "go",   "rustc", "javac", "gradle", "mvn",   "dotnet",
        "python", "python3", "node", "ruby", "php",   "lua",
    };
    for (const char* w : kWrite) {
        if (c == w) return true;
    }
    return false;
}

// git 子命令：只读 / 需写 / 需联网
bool gitIsReadOnly(const std::string& sub) {
    static const char* kRead[] = {"status", "diff",  "log",   "show",  "blame",
                                  "describe", "rev-parse", "ls-files", "shortlog",
                                  "reflog", "cat-file", "grep", "whatchanged"};
    for (const char* r : kRead) {
        if (sub == r) return true;
    }
    if (sub == "branch" || sub == "remote" || sub == "tag" || sub == "stash") {
        return true;  // 可能是写操作，但风险低；实际写隐藏文件仍会被 High 捕获
    }
    // 注意：config 不在此列。git config 会写 ~/.gitconfig，只有显式查询才算只读，
    // 由 gitConfigIsReadOnly 单独判断。
    return false;
}

// 去掉 token 两端的引号（用于识别被引号包裹的选项/命令名）
std::string stripQuotes(const std::string& s) {
    std::string p = s;
    while (!p.empty() && (p.front() == '"' || p.front() == '\'')) p.erase(p.begin());
    while (!p.empty() && (p.back() == '"' || p.back() == '\'')) p.pop_back();
    return p;
}

// find 的危险动作选项：-delete 会删文件，-exec/-execdir/-ok/-okdir 会执行任意命令
std::string findDangerReason(const std::vector<std::string>& toks, size_t cmdIdx) {
    static const char* kExecFlags[] = {"-exec", "-execdir", "-ok", "-okdir"};
    for (size_t i = cmdIdx + 1; i < toks.size(); ++i) {
        const std::string t = stripQuotes(toks[i]);
        if (t == "-delete") return "可删除文件";
        for (const char* f : kExecFlags) {
            if (t == f) return "可执行任意命令";
        }
    }
    return "";
}

// git config 只有带 --get/--list/-l 时才是只读查询，其余会写 ~/.gitconfig
bool gitConfigIsReadOnly(const std::vector<std::string>& toks, size_t subIdx) {
    for (size_t i = subIdx + 1; i < toks.size(); ++i) {
        const std::string t = toLower(stripQuotes(toks[i]));
        if (t == "--get" || t == "--list" || t == "-l") return true;
    }
    return false;
}

// 高危模式（任何情况下都不执行）
bool hitsBlockedPattern(const std::string& norm) {
    static const char* kBlockedTokens[] = {"sudo",  "mkfs",     "shutdown", "reboot",
                                          "halt",  "poweroff", "mount",    "umount",
                                          "visudo", "useradd", "userdel",  "usermod",
                                          "passwd", "iptables", "nft",     "chattr",
                                          "fdisk", "parted",   "mkswap",   "swapon"};
    for (const char* t : kBlockedTokens) {
        // 作为独立 token 出现
        size_t pos = 0;
        while ((pos = norm.find(t, pos)) != std::string::npos) {
            const bool leftOk = pos == 0 || !std::isalnum(static_cast<unsigned char>(norm[pos - 1]));
            const size_t end = pos + std::strlen(t);
            const bool rightOk = end >= norm.size() ||
                                 !std::isalnum(static_cast<unsigned char>(norm[end]));
            if (leftOk && rightOk) return true;
            pos = end;
        }
    }
    static const char* kBlockedSubstrings[] = {
        "rm -rf /", "rm -fr /", "rm -rf ~", "rm -rf $home", ":(){", "history -c",
        ">/etc/",   "/etc/passwd", "/etc/shadow", ">/dev/sd", ">/dev/nvme",
        "dd of=/dev", "of=/dev/", "if=/dev/sd", "if=/dev/nvme", "| sh", "|sh", "| bash",
        "|bash", "eval $(", "authorized_keys",
        ">/proc/sys", "chmod 777 /", "chmod -r 777 /", "> /etc/", "/boot/",
    };
    for (const char* s : kBlockedSubstrings) {
        if (contains(norm, s)) return true;
    }
    return false;
}

struct SegmentResult {
    Privilege level = Privilege::Low;
    std::string reason;
};

void bump(Privilege& cur, std::string& reason, Privilege lvl, const std::string& why) {
    auto rank = [](Privilege p) {
        switch (p) {
            case Privilege::Low: return 0;
            case Privilege::Medium: return 1;
            case Privilege::High: return 2;
            case Privilege::Blocked: return 3;
        }
        return 0;
    };
    if (rank(lvl) > rank(cur)) {
        cur = lvl;
        reason = why;
    } else if (rank(lvl) == rank(cur) && !why.empty() && !contains(reason, why)) {
        reason += "；" + why;
    }
}

// 拆分 shell 命令（|、&&、||、;、换行）——不做引号解析，宁可保守多切
std::vector<std::string> splitSegments(const std::string& cmd) {
    std::vector<std::string> out;
    std::string cur;
    for (size_t i = 0; i < cmd.size(); ++i) {
        const char c = cmd[i];
        if (c == '\n' || c == ';') {
            out.push_back(cur);
            cur.clear();
        } else if (c == '|' && i + 1 < cmd.size() && cmd[i + 1] == '|') {
            out.push_back(cur);
            cur.clear();
            ++i;
        } else if (c == '&' && i + 1 < cmd.size() && cmd[i + 1] == '&') {
            out.push_back(cur);
            cur.clear();
            ++i;
        } else if (c == '|' || c == '&') {
            out.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    out.push_back(cur);
    return out;
}

std::vector<std::string> tokenize(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (!cur.empty()) {
                out.push_back(cur);
                cur.clear();
            }
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

// 判断 token 是否为"像路径"的写入目标，且是隐藏路径
bool isHiddenWriteTarget(const std::string& tok) {
    std::string p = tok;
    if (!p.empty() && (p.front() == '"' || p.front() == '\'')) p.erase(p.begin());
    while (!p.empty() && (p.back() == '"' || p.back() == '\'')) p.pop_back();
    if (p.empty() || p == "-") return false;
    if (p[0] == '-') return false;               // 选项
    if (p.rfind("http://", 0) == 0 || p.rfind("https://", 0) == 0) return false;
    return isHiddenPath(p);
}

}  // namespace

CommandCheck classifyCommand(const std::string& command) {
    CommandCheck out;
    const std::string raw = trim(command);
    if (raw.empty()) {
        out.level = Privilege::Blocked;
        out.reason = "命令为空";
        return out;
    }
    const std::string norm = toLower(raw);

    if (hitsBlockedPattern(norm)) {
        out.level = Privilege::Blocked;
        out.reason = "命中高危操作黑名单";
        return out;
    }

    Privilege level = Privilege::Low;
    std::string reason;

    for (const auto& segRaw : splitSegments(raw)) {
        const std::string seg = trim(segRaw);
        if (seg.empty()) continue;

        // 重定向写入：> / >> 一律视为写文件
        bool redirectWrite = contains(seg, ">");
        std::vector<std::string> targets;
        if (redirectWrite) {
            // 抓 > 或 >> 后面的 token
            const auto toks = tokenize(seg);
            for (size_t i = 0; i < toks.size(); ++i) {
                if (toks[i] == ">" || toks[i] == ">>" || toks[i].rfind(">>", 0) == 0 ||
                    toks[i].rfind(">", 0) == 0) {
                    std::string t = toks[i];
                    if (t == ">" || t == ">>") {
                        if (i + 1 < toks.size()) targets.push_back(toks[i + 1]);
                    } else {
                        t.erase(0, t[1] == '>' ? 2 : 1);
                        if (!t.empty()) targets.push_back(t);
                    }
                }
            }
        }

        auto toks = tokenize(seg);
        if (toks.empty()) continue;

        // 跳过前置环境变量赋值 FOO=bar
        size_t idx = 0;
        while (idx < toks.size() && contains(toks[idx], "=") && toks[idx].find('=') > 0 &&
               !contains(toks[idx], "/")) {
            ++idx;
        }
        if (idx >= toks.size()) continue;
        std::string cmd = toLower(toks[idx]);
        // 去掉路径前缀 ./script -> script
        const auto slash = cmd.find_last_of('/');
        if (slash != std::string::npos) cmd = cmd.substr(slash + 1);

        // 该段的写入目标是否隐藏
        bool hiddenTarget = false;
        for (const auto& t : targets) {
            if (isHiddenWriteTarget(t)) hiddenTarget = true;
        }

        // 命令名里含引号：r''m 这类拼接可绕过黑名单，保守按 medium 处理
        if (cmd.find_first_of("\"'") != std::string::npos) {
            if (hiddenTarget) bump(level, reason, Privilege::High, "写入隐藏文件");
            else bump(level, reason, Privilege::Medium, "命令名含引号拼接");
            continue;
        }

        // find 的 -delete/-exec 等动作能删文件、能执行任意命令，不能当只读放行
        if (cmd == "find") {
            const std::string findWhy = findDangerReason(toks, idx);
            if (redirectWrite || !findWhy.empty()) {
                if (redirectWrite) {
                    if (hiddenTarget) bump(level, reason, Privilege::High, "写入隐藏文件");
                    else bump(level, reason, Privilege::Medium, "重定向写文件");
                }
                if (!findWhy.empty()) bump(level, reason, Privilege::Medium, findWhy);
                continue;
            }
        }

        if (isReadOnlyCmd(cmd)) {
            // 只读命令但带 > 重定向 => 写文件
            if (redirectWrite) {
                if (hiddenTarget) bump(level, reason, Privilege::High, "写入隐藏文件");
                else bump(level, reason, Privilege::Medium, "重定向写文件");
            } else {
                bump(level, reason, Privilege::Low, "");
            }
            continue;
        }

        if (cmd == "git") {
            std::string sub = (idx + 1 < toks.size()) ? toLower(toks[idx + 1]) : "";
            // git config 会写 ~/.gitconfig，只有 --get/--list/-l 才是只读查询
            const bool subReadOnly = (sub == "config") ? gitConfigIsReadOnly(toks, idx + 1)
                                                       : gitIsReadOnly(sub);
            if (subReadOnly && !redirectWrite) {
                bump(level, reason, Privilege::Low, "");
            } else {
                if (hiddenTarget) bump(level, reason, Privilege::High, "写入隐藏文件");
                else bump(level, reason, Privilege::Medium, "执行 git 写操作");
            }
            continue;
        }

        if (isNetworkCmd(cmd)) {
            // 该段其余参数里出现隐藏写入目标也要提级
            for (size_t i = idx + 1; i < toks.size(); ++i) {
                if (isHiddenWriteTarget(toks[i])) hiddenTarget = true;
            }
            if (hiddenTarget) bump(level, reason, Privilege::High, "联网并写入隐藏文件");
            else bump(level, reason, Privilege::Medium, "联网请求");
            continue;
        }

        if (isWriteCmd(cmd)) {
            for (size_t i = idx + 1; i < toks.size(); ++i) {
                if (isHiddenWriteTarget(toks[i])) hiddenTarget = true;
            }
            if (hiddenTarget) bump(level, reason, Privilege::High, "写入隐藏文件");
            else bump(level, reason, Privilege::Medium, "写入/修改文件或执行构建");
            continue;
        }

        // 认识不了：保守按"执行命令"处理（Medium）
        if (hiddenTarget) bump(level, reason, Privilege::High, "写入隐藏文件");
        else bump(level, reason, Privilege::Medium, "执行命令");
    }

    if (level == Privilege::Low && reason.empty()) reason = "只读操作";
    out.level = level;
    out.reason = reason;
    return out;
}

ShellRunner::ShellRunner(ShellConfig cfg) : cfg_(std::move(cfg)) {
    if (cfg_.audit_log_path.empty() && !cfg_.workspace_root.empty()) {
        cfg_.audit_log_path =
            (fs::path(cfg_.workspace_root) / ".agent_audit.log").string();
    }
}

void ShellRunner::audit(const std::string& command, Privilege level, const std::string& decision,
                        const std::string& detail, int exit_code) {
    appendAudit(cfg_.audit_log_path, "run_command", command, level, decision, detail, exit_code);
}

bool ShellRunner::approve(const std::string& command, Privilege level,
                          const std::string& reason) {
    if (!cfg_.approver) return false;
    return cfg_.approver("run_command: " + command, level, reason);
}

CommandResult ShellRunner::run(const std::string& command, bool self_confirmed,
                               const std::string& purpose) {
    CommandResult res;
    const CommandCheck chk = classifyCommand(command);
    res.level = chk.level;

    if (chk.level == Privilege::Blocked) {
        res.note = "命令被安全策略拦截（" + chk.reason + "），未执行";
        audit(command, chk.level, "blocked", chk.reason, -1);
        return res;
    }

    // AI 自己确认环节
    if (needsSelfConfirm(chk.level) && !self_confirmed) {
        res.note = "该操作属于 " + toString(chk.level) + " 级（" + chk.reason +
                   "），需要模型显式确认后才能执行";
        audit(command, chk.level, "needs_self_confirm", chk.reason, -1);
        return res;
    }
    if (needsUserAuth(chk.level)) {
        if (cfg_.allow_high_without_approval) {
            res.approved = true;
            audit(command, chk.level, "approved_by_flag", purpose, -1);
        } else if (!approve(command, chk.level, chk.reason)) {
            res.note = "高权限操作需要用户认证（" + chk.reason + "），认证未通过，已拒绝";
            audit(command, chk.level, "denied", chk.reason, -1);
            return res;
        } else {
            res.approved = true;
        }
    }

    auto executed = execute(command);
    executed.level = chk.level;
    executed.approved = res.approved;
    audit(command, chk.level, "executed", purpose.empty() ? chk.reason : purpose,
          executed.exit_code);
    return executed;
}

CommandResult ShellRunner::execute(const std::string& command) {
    CommandResult res;

#ifdef _WIN32
    const std::string shell_cmd = "cmd.exe";
    std::vector<std::string> shell_args = {"/c", command};
#else
    const std::string shell_cmd = "/bin/sh";
    std::vector<std::string> shell_args = {"-c", command};
#endif

    std::map<std::string, std::string> extra_env = {{"AGENT_SHELL", "1"}};
    if (!cfg_.workspace_root.empty()) extra_env["PWD"] = cfg_.workspace_root;

    std::vector<std::string> strip;
    if (cfg_.sanitize_env) {
        strip = {"KEY", "TOKEN", "SECRET", "PASSWORD", "PASSWD", "CREDENTIAL"};
    }

    platform::ChildProcess child;
    std::string spawn_err;
    if (!child.spawn(shell_cmd, shell_args, extra_env, cfg_.workspace_root, strip, &spawn_err,
                     &cfg_.sandbox)) {
        res.note = "启动失败: " + spawn_err;
        return res;
    }
    child.closeStdin();  // 子进程不应读 stdin

    std::string out;
    out.reserve(4096);
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(std::max(1, cfg_.timeout_sec));
    char buf[8192];

    while (true) {
        if (g_interrupted) {
            res.note = "被用户中断（Ctrl+C）";
            child.kill();
            break;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            res.timed_out = true;
            child.kill();
            break;
        }
        const auto remain_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
        const long n = child.readSome(buf, sizeof(buf),
                                      static_cast<int>(std::min<long long>(remain_ms, 200)));
        if (n < 0) break;  // EOF：子进程结束
        if (n == 0) continue;
        const std::size_t chunk = static_cast<std::size_t>(n);
        if (out.size() + chunk > cfg_.max_output_bytes) {
            out.append(buf, cfg_.max_output_bytes - out.size());
            res.truncated = true;
            child.kill();
            break;
        }
        out.append(buf, chunk);
    }

    res.executed = true;
    res.output = std::move(out);

    if (res.timed_out) {
        res.note = "执行超时（" + std::to_string(cfg_.timeout_sec) + " 秒），已强制终止";
        res.exit_code = 124;
    } else if (res.truncated) {
        res.note = "输出超过上限，已截断并终止进程";
        res.exit_code = 125;
    } else if (res.note.empty()) {
        const int code = child.waitExit(2000);
        res.exit_code = code < 0 ? 0 : code;
    }
    return res;
}

nlohmann::json ShellConfig::toJson() const {
    return {{"enabled", enabled},
            {"workspace_root", workspace_root},
            {"timeout_sec", timeout_sec},
            {"max_output_bytes", max_output_bytes},
            {"allow_high_without_approval", allow_high_without_approval},
            {"sanitize_env", sanitize_env},
            {"sandbox", sandbox.toJson()}};
}

ShellConfig ShellConfig::fromJson(const nlohmann::json& j) {
    ShellConfig c;
    if (!j.is_object()) return c;
    c.enabled = j.value("enabled", c.enabled);
    c.workspace_root = j.value("workspace_root", c.workspace_root);
    c.timeout_sec = j.value("timeout_sec", c.timeout_sec);
    c.max_output_bytes = j.value("max_output_bytes", c.max_output_bytes);
    c.allow_high_without_approval = j.value("allow_high_without_approval", c.allow_high_without_approval);
    c.sanitize_env = j.value("sanitize_env", c.sanitize_env);
    if (j.contains("sandbox")) c.sandbox = SandboxConfig::fromJson(j["sandbox"]);
    return c;
}

Tool makeShellTool(ShellConfig cfg) {
    Tool t;
    t.name = "run_command";
    t.description =
        "在项目工作目录执行 shell 命令，返回 stdout+stderr 和退出码。"
        "多步操作请合并成一次调用：用 commands 数组按顺序执行多条命令，"
        "或用 && 串联，不要拆成多次调用。"
        "权限分级：只读命令（ls/cat/grep/git status 等）自动执行；"
        "写文件、执行构建、联网属于 medium，必须在 purpose 里说明意图并设置 confirm=true；"
        "写入隐藏文件（.env、.git/config、.bashrc 等）属于 high，需要用户认证；"
        "sudo/mkfs/rm -rf //写 /etc 等会被直接拦截。";
    t.parameters = nlohmann::json{
        {"type", "object"},
        {"properties",
         {{"command", {{"type", "string"}, {"description", "单条要执行的完整 shell 命令"}}},
          {"commands",
           {{"type", "array"},
            {"items", {{"type", "string"}}},
            {"description", "批量顺序执行的命令列表（最多 20 条），按给定顺序运行"}}},
          {"purpose",
           {{"type", "string"},
            {"description", "这批命令要达成什么目的（写/执行/联网类必填）"}}},
          {"confirm",
           {{"type", "boolean"},
            {"description", "对写/执行/联网类命令必须显式设为 true"}}}}},
        {"required", nlohmann::json::array()}};

    t.handler = [cfg](const nlohmann::json& args) -> std::string {
        // 汇总单条与批量命令
        std::vector<std::string> cmds;
        if (args.contains("commands")) {
            const auto& arr = args["commands"];
            if (arr.is_array()) {
                for (const auto& v : arr) {
                    if (v.is_string() && !trim(v.get<std::string>()).empty()) {
                        cmds.push_back(v.get<std::string>());
                    }
                }
            } else if (arr.is_string()) {
                cmds.push_back(arr.get<std::string>());
            }
        }
        if (cmds.empty()) {
            const std::string single = args.value("command", "");
            if (!trim(single).empty()) cmds.push_back(single);
        }
        if (cmds.empty()) return std::string("请提供 command 或 commands");
        if (cmds.size() > 20) cmds.resize(20);

        const std::string purpose = args.value("purpose", "");
        const bool confirm = args.value("confirm", false);
        const bool multi = cmds.size() > 1;

        // 批内取最高权限级别，任何一条被拦截都整体拒绝
        Privilege worst = Privilege::Low;
        std::string worstReason;
        auto rank = [](Privilege p) {
            switch (p) {
                case Privilege::Low: return 0;
                case Privilege::Medium: return 1;
                case Privilege::High: return 2;
                case Privilege::Blocked: return 3;
            }
            return 0;
        };
        std::vector<CommandCheck> checks;
        checks.reserve(cmds.size());
        for (const auto& c : cmds) {
            const CommandCheck chk = classifyCommand(c);
            checks.push_back(chk);
            if (rank(chk.level) > rank(worst)) {
                worst = chk.level;
                worstReason = chk.reason;
            }
        }

        if (worst == Privilege::Blocked) {
            std::ostringstream os;
            os << "已拦截：批量命令中包含 blocked 级操作，整批都不执行。\n";
            for (size_t i = 0; i < cmds.size(); ++i) {
                if (checks[i].level == Privilege::Blocked) {
                    os << "  [" << i + 1 << "] " << cmds[i] << " -> " << checks[i].reason << "\n";
                }
            }
            return os.str();
        }
        if (needsSelfConfirm(worst) && (!confirm || trim(purpose).empty())) {
            return "需要你先自行确认：这批命令最高为 " + toString(worst) + " 级（" + worstReason +
                   "）。请重新调用 run_command，填写 purpose 说明目的，并设置 confirm=true。";
        }

        ShellRunner runner(cfg);
        std::ostringstream os;
        if (multi) os << "共 " << cmds.size() << " 条命令，按顺序执行：\n";
        for (size_t i = 0; i < cmds.size(); ++i) {
            const CommandResult r = runner.run(cmds[i], confirm, purpose);
            if (multi) os << "\n[" << i + 1 << "/" << cmds.size() << "] " << cmds[i] << "\n";
            if (!r.executed) {
                os << "未执行：" << (r.note.empty() ? "原因不明" : r.note) << "\n";
                continue;
            }
            os << "退出码: " << r.exit_code << "\n";
            if (!r.note.empty()) os << r.note << "\n";
            os << (r.output.empty() ? "(无输出)" : r.output);
            if (!r.output.empty() && r.output.back() != '\n') os << "\n";
        }
        return os.str();
    };
    return t;
}

}  // namespace agent
