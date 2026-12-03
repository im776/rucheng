// 沙箱（Landlock）测试：写入限制、读/执行不受限、禁止联网
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "agent/platform.hpp"
#include "agent/sandbox.hpp"

namespace fs = std::filesystem;

namespace {
int failures = 0;
void expect(bool cond, const std::string& what) {
    std::cout << (cond ? "  ✓ " : "  ✗ ") << what << "\n";
    if (!cond) ++failures;
}

// 在受限子进程里跑一组探测，返回退出码
int runInSandbox(const std::string& inside, const std::string& outside, bool allow_network) {
    const pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        agent::SandboxConfig cfg;
        cfg.mode = agent::SandboxMode::Auto;
        cfg.allow_network = allow_network;
        std::string err;
        if (!agent::applySandbox(cfg, inside, &err)) {
            std::cout << "applySandbox 失败: " << err << "\n";
            _exit(3);
        }
        // 1) 工作目录内可写
        {
            std::ofstream o(fs::path(inside) / "inside.txt", std::ios::trunc);
            o << "ok";
            o.close();
            if (!o) _exit(10);
        }
        // 2) 临时目录仍可写（/tmp 在允许列表里）
        {
            std::ofstream o("/tmp/rucheng_sbx_probe.tmp", std::ios::trunc);
            o << "ok";
            o.close();
            if (!o) _exit(11);
        }
        // 3) 工作目录之外不可写
        {
            std::ofstream o(outside, std::ios::trunc);
            if (o) {  // 居然写成功了
                o.close();
                _exit(12);
            }
        }
        // 4) 读不受限制
        {
            std::ifstream i("/etc/hostname");
            if (!i) _exit(13);
        }
        // 5) 禁止联网时 connect 应失败
        if (!allow_network) {
            const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
            if (fd >= 0) {
                sockaddr_in addr{};
                addr.sin_family = AF_INET;
                addr.sin_port = htons(9);
                addr.sin_addr.s_addr = htonl(0x7f000001);
                const int rc = ::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
                ::close(fd);
                if (rc == 0) _exit(14);  // 居然连上了
            }
        }
        _exit(0);
    }
    int status = 0;
    ::waitpid(pid, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

int runControl(const std::string& outside) {
    const pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        std::ofstream o(outside, std::ios::trunc);
        o << "control";
        o.close();
        if (!o) _exit(20);
        _exit(0);
    }
    int status = 0;
    ::waitpid(pid, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

std::string codeMeaning(int code) {
    switch (code) {
        case 0: return "全部符合预期";
        case 3: return "applySandbox 失败";
        case 10: return "工作目录内写入被拒绝";
        case 11: return "/tmp 写入被拒绝";
        case 12: return "工作目录外居然能写（沙箱未生效）";
        case 13: return "读 /etc/hostname 被拒绝";
        case 14: return "禁止联网却连上了";
        case 20: return "对照用例都写不进去（环境本身不可写，用例无意义）";
        default: return "异常退出";
    }
}
}  // namespace

int main() {
    using namespace agent;

    std::cout << "=== 平台探测 ===\n";
    const SandboxStatus st = probeSandbox();
    std::cout << "  内核能力: " << (st.supported ? st.reason : st.reason) << "\n";
    expect(!st.reason.empty(), "探测结果带说明文字");
    if (!st.supported) {
        std::cout << "\n当前内核/平台不支持 Landlock，跳过强制约束用例（不视为失败）\n";
        std::cout << "\n全部通过 ✅（失败数: " << failures << "）\n";
        return failures == 0 ? 0 : 1;
    }
    expect(st.abi >= 1, "Landlock ABI >= 1");

    std::cout << "\n=== 可写目录清单 ===\n";
    const auto writable = defaultWritablePaths("/tmp/rucheng_sbx_ws");
    expect(!writable.empty(), "至少有一个可写目录");
    bool has_ws = false, has_tmp = false;
    for (const auto& p : writable) {
        if (p == "/tmp/rucheng_sbx_ws") has_ws = true;
        if (p == "/tmp") has_tmp = true;
    }
    expect(has_ws, "工作目录在允许列表内");
    expect(has_tmp, "/tmp 在允许列表内");

    std::cout << "\n=== 配置序列化 ===\n";
    SandboxConfig cfg;
    cfg.mode = SandboxMode::Strict;
    cfg.allow_network = false;
    const auto j = cfg.toJson();
    const auto back = SandboxConfig::fromJson(j);
    expect(toString(back.mode) == "strict", "mode 往返一致");
    expect(!back.allow_network, "allow_network 往返一致");
    expect(toString(SandboxConfig::fromJson("off").mode) == "off", "字符串写法 off");
    expect(toString(SandboxConfig::fromJson({{"enabled", false}}).mode) == "off", "布尔写法 false → off");
    expect(toString(SandboxConfig::fromJson({{"enabled", true}}).mode) == "auto", "布尔写法 true → auto");
    expect(SandboxConfig::fromJson(nlohmann::json()).mode == SandboxMode::Auto, "缺省为 auto");

    std::cout << "\n=== 子进程实际受限情况 ===\n";
    const fs::path base = fs::temp_directory_path() / "rucheng_sbx_test";
    std::error_code ec;
    fs::remove_all(base, ec);
    fs::create_directories(base / "inside", ec);
    const std::string inside = (base / "inside").string();
    // 对照组路径：仓库 build 目录（本进程可写，但不在沙箱允许列表里）
    const fs::path build_dir = fs::current_path() / "build";
    fs::create_directories(build_dir, ec);
    const std::string outside = (build_dir / "rucheng_sbx_outside_probe").string();

    const int control = runControl(outside);
    expect(control == 0, "对照组：不施加沙箱时该路径可写（" + codeMeaning(control) + "）");
    fs::remove(outside, ec);

    const int code = runInSandbox(inside, outside, true);
    expect(code == 0, "沙箱内行为符合预期：" + codeMeaning(code));

    const int noNet = runInSandbox(inside, outside, false);
    if (st.abi >= 4) {
        expect(noNet == 0, "禁止联网生效：" + codeMeaning(noNet));
    } else {
        std::cout << "  · ABI < 4，跳过禁止联网用例\n";
    }

    fs::remove_all(base, ec);
    fs::remove(outside);
    std::remove("/tmp/rucheng_sbx_probe.tmp");

    std::cout << "\n全部通过 ✅（失败数: " << failures << "）\n";
    return failures == 0 ? 0 : 1;
}
