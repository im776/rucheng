#pragma once
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "agent/sandbox.hpp"

namespace agent {
namespace platform {

// 子进程 + 管道封装：屏蔽 POSIX(fork/exec/poll) 与 Windows(CreateProcess/ReadFile) 差异
//
// POSIX 实现：fork + execvp，stdout/stderr 合并到同一读管道，子进程独立进程组
// Windows 实现：CreateProcessW + CreatePipe，hStdError 指向同一个写管道
class ChildProcess {
public:
    ChildProcess();
    ~ChildProcess();

    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;

    // 启动进程；stderr 默认合并进 stdout
    // env_strip_substrings：名字包含这些子串（不区分大小写）的环境变量不会传给子进程
    // sandbox 非空且未关闭时，子进程在 exec 前会被 Landlock 限制（写只限工作目录等）
    bool spawn(const std::string& command, const std::vector<std::string>& args,
               const std::map<std::string, std::string>& extra_env, const std::string& cwd,
               const std::vector<std::string>& env_strip_substrings, std::string* error,
               const SandboxConfig* sandbox = nullptr);

    // 向子进程 stdin 写入
    bool writeStdin(const char* data, std::size_t len, std::string* error);

    // 关闭 stdin（通知对端 EOF）
    void closeStdin();

    // 读取一段输出：>0 读到字节数；0 超时；-1 EOF 或错误
    long readSome(char* buffer, std::size_t capacity, int timeout_ms);

    // 终止整个进程组/进程树
    void kill();

    // 是否已结束
    bool running() const;

    // 等待退出并返回退出码（超时返回 -1）；调用后进程不可再用
    int waitExit(int timeout_ms);

    bool started() const { return started_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    bool started_ = false;
};

// 系统级工具
bool isatty_stdin();
std::string homeDir();

// 线程安全的本地时间：POSIX localtime_r / Windows localtime_s
void localTime(std::time_t t, std::tm* out);

// 用系统默认浏览器打开 URL（失败静默，仅返回是否成功派发）
bool openUrl(const std::string& url);

// 给文件加可执行权限（POSIX 走 chmod，Windows 无需操作，返回 true）
bool makeExecutable(const std::string& path);

// ---------------------------------------------------------------------------
// 套接字抽象（POSIX fd / Windows SOCKET）
// ---------------------------------------------------------------------------
#ifdef _WIN32
using socket_t = std::uintptr_t;
constexpr socket_t kInvalidSocket = static_cast<socket_t>(~0ull);
#else
using socket_t = int;
constexpr socket_t kInvalidSocket = -1;
#endif

bool netInit();        // Windows: WSAStartup；POSIX: 无操作
void netShutdown();
socket_t netListen(const std::string& host, int port, std::string* error);
socket_t netAccept(socket_t listen_socket);
int netSendAll(socket_t sock, const char* data, std::size_t len);
long netRecv(socket_t sock, char* buffer, std::size_t capacity, int timeout_ms);
void netClose(socket_t sock);
void netShutdownBoth(socket_t sock);
std::string netLastError();

}  // namespace platform
}  // namespace agent
