#include "agent/platform.hpp"

#include <cctype>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
// ===========================================================================
// Windows 实现
// ===========================================================================
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>

#include <windows.h>
#include <io.h>      // _isatty / _fileno

#include <cstdio>
#include <cstdlib>
#include <vector>

namespace agent {
namespace platform {
namespace {

std::string quoteArg(const std::string& a) {
    if (a.empty()) return "\"\"";
    if (a.find_first_of(" \t\"") == std::string::npos) return a;
    std::string out = "\"";
    for (char c : a) {
        if (c == '"') out += "\\\"";
        else out += c;
    }
    out += "\"";
    return out;
}

std::string lastError() {
    const DWORD code = GetLastError();
    char* msg = nullptr;
    FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM, nullptr, code, 0,
                   reinterpret_cast<char*>(&msg), 0, nullptr);
    std::string out = msg ? msg : ("Win32 error " + std::to_string(code));
    if (msg) LocalFree(msg);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
}

}  // namespace

struct ChildProcess::Impl {
    HANDLE process = nullptr;
    HANDLE stdin_write = nullptr;
    HANDLE stdout_read = nullptr;
    bool        exited = false;
};

ChildProcess::ChildProcess() : impl_(new Impl) {}
ChildProcess::~ChildProcess() {
    kill();
    if (impl_->stdin_write) CloseHandle(impl_->stdin_write);
    if (impl_->stdout_read) CloseHandle(impl_->stdout_read);
    if (impl_->process) CloseHandle(impl_->process);
}

namespace {
bool shouldStrip(const std::string& name, const std::vector<std::string>& markers) {
    std::string upper;
    upper.reserve(name.size());
    for (char c : name) upper += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    for (const auto& m : markers) {
        std::string mu;
        for (char c : m) mu += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (!mu.empty() && upper.find(mu) != std::string::npos) return true;
    }
    return false;
}
}  // namespace

bool ChildProcess::spawn(const std::string& command, const std::vector<std::string>& args,
                         const std::map<std::string, std::string>& extra_env,
                         const std::string& cwd,
                         const std::vector<std::string>& env_strip_substrings,
                         std::string* error, const SandboxConfig* sandbox) {
    if (sandbox && sandbox->mode == SandboxMode::Strict && !probeSandbox().supported) {
        if (error) *error = probeSandbox().reason;
        return false;
    }

    SECURITY_ATTRIBUTES sa {sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};

    HANDLE in_read = nullptr, in_write = nullptr;
    HANDLE out_read = nullptr, out_write = nullptr;
    if (!CreatePipe(&in_read, &in_write, &sa, 0) || !CreatePipe(&out_read, &out_write, &sa, 0)) {
        if (error) *error = "CreatePipe 失败: " + lastError();
        return false;
    }
    SetHandleInformation(in_write, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0);

    std::string cmdline = quoteArg(command);
    for (const auto& a : args) cmdline += " " + quoteArg(a);

    STARTUPINFOA si {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = in_read;
    si.hStdOutput = out_write;
    si.hStdError = out_write;  // stderr 合并进 stdout

    PROCESS_INFORMATION pi {};

    std::string env_block;
    {
        LPCH current = GetEnvironmentStringsA();
        env_block.reserve(4096);
        for (LPCH p = current; *p;) {
            const std::string kv = p;
            p += kv.size() + 1;
            bool overridden = false;
            for (const auto& kv2 : extra_env) {
                if (kv.rfind(kv2.first + "=", 0) == 0) overridden = true;
            }
            const auto eq = kv.find('=');
            const std::string name = eq == std::string::npos ? kv : kv.substr(0, eq);
            if (!overridden && !shouldStrip(name, env_strip_substrings)) env_block += kv + '\0';
        }
        FreeEnvironmentStringsA(current);
        for (const auto& kv : extra_env) env_block += kv.first + "=" + kv.second + '\0';
        env_block += '\0';
    }

    std::vector<char> cmd_buf(cmdline.begin(), cmdline.end());
    cmd_buf.push_back('\0');

    const BOOL ok = CreateProcessA(
        nullptr, cmd_buf.data(), nullptr, nullptr, TRUE, CREATE_NEW_PROCESS_GROUP,
        env_block.empty() ? nullptr : env_block.data(),
        cwd.empty() ? nullptr : cwd.c_str(), &si, &pi);

    CloseHandle(in_read);
    CloseHandle(out_write);

    if (!ok) {
        if (error) *error = "CreateProcess 失败: " + lastError() + " (" + cmdline + ")";
        CloseHandle(in_write);
        CloseHandle(out_read);
        return false;
    }

    CloseHandle(pi.hThread);
    impl_->process = pi.hProcess;
    impl_->stdin_write = in_write;
    impl_->stdout_read = out_read;
    started_ = true;
    return true;
}

bool ChildProcess::writeStdin(const char* data, std::size_t len, std::string* error) {
    if (!impl_->stdin_write) {
        if (error) *error = "stdin 已关闭";
        return false;
    }
    DWORD written = 0;
    if (!WriteFile(impl_->stdin_write, data, static_cast<DWORD>(len), &written, nullptr)) {
        if (error) *error = "写入失败: " + lastError();
        return false;
    }
    return written == len;
}

void ChildProcess::closeStdin() {
    if (impl_->stdin_write) {
        CloseHandle(impl_->stdin_write);
        impl_->stdin_write = nullptr;
    }
}

long ChildProcess::readSome(char* buffer, std::size_t capacity, int timeout_ms) {
    if (!impl_->stdout_read) return -1;
    const auto deadline = GetTickCount64() + static_cast<ULONGLONG>(timeout_ms < 0 ? 0 : timeout_ms);
    while (true) {
        DWORD available = 0;
        if (PeekNamedPipe(impl_->stdout_read, nullptr, 0, nullptr, &available, nullptr)) {
            if (available > 0) {
                DWORD got = 0;
                const DWORD want = static_cast<DWORD>(std::min<std::size_t>(capacity, available));
                if (!ReadFile(impl_->stdout_read, buffer, want, &got, nullptr) || got == 0) return -1;
                return static_cast<long>(got);
            }
        } else {
            return -1;  // 管道已关闭
        }
        if (timeout_ms >= 0 && GetTickCount64() >= deadline) return 0;
        Sleep(10);
    }
}

void ChildProcess::kill() {
    if (impl_->process && !impl_->exited) {
        TerminateProcess(impl_->process, 1);
        WaitForSingleObject(impl_->process, 2000);
        impl_->exited = true;
    }
}

bool ChildProcess::running() const {
    if (!impl_->process) return false;
    DWORD code = 0;
    if (!GetExitCodeProcess(impl_->process, &code)) return false;
    return code == STILL_ACTIVE;
}

int ChildProcess::waitExit(int timeout_ms) {
    if (!impl_->process) return -1;
    const DWORD wait = WaitForSingleObject(impl_->process, static_cast<DWORD>(timeout_ms < 0 ? 0 : timeout_ms));
    if (wait != WAIT_OBJECT_0) return -1;
    DWORD code = 0;
    if (!GetExitCodeProcess(impl_->process, &code)) return -1;
    impl_->exited = true;
    return static_cast<int>(code);
}


bool netInit() {
    WSADATA wsa;
    return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
}
void netShutdown() { WSACleanup(); }
std::string netLastError() {
    const int code = WSAGetLastError();
    char* msg = nullptr;
    FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM, nullptr,
                   static_cast<DWORD>(code), 0, reinterpret_cast<char*>(&msg), 0, nullptr);
    std::string out = msg ? msg : ("WSA error " + std::to_string(code));
    if (msg) LocalFree(msg);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
}
socket_t netListen(const std::string& host, int port, std::string* error) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        if (error) *error = netLastError();
        return kInvalidSocket;
    }
    BOOL one = TRUE;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&one), sizeof(one));
    sockaddr_in addr {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<u_short>(port));
    inet_pton(AF_INET, host.c_str(), &addr.sin_addr);
    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        if (error) *error = netLastError();
        closesocket(s);
        return kInvalidSocket;
    }
    if (listen(s, 16) != 0) {
        if (error) *error = netLastError();
        closesocket(s);
        return kInvalidSocket;
    }
    return static_cast<socket_t>(s);
}
socket_t netAccept(socket_t listen_socket) {
    SOCKET s = accept(static_cast<SOCKET>(listen_socket), nullptr, nullptr);
    return s == INVALID_SOCKET ? kInvalidSocket : static_cast<socket_t>(s);
}
int netSendAll(socket_t sock, const char* data, std::size_t len) {
    std::size_t sent = 0;
    while (sent < len) {
        const int n = send(static_cast<SOCKET>(sock), data + sent, static_cast<int>(len - sent), 0);
        if (n <= 0) return -1;
        sent += static_cast<std::size_t>(n);
    }
    return 0;
}
long netRecv(socket_t sock, char* buffer, std::size_t capacity, int timeout_ms) {
    const ULONGLONG deadline = GetTickCount64() + static_cast<ULONGLONG>(timeout_ms < 0 ? 0 : timeout_ms);
    while (true) {
        const int n = recv(static_cast<SOCKET>(sock), buffer, static_cast<int>(capacity), 0);
        if (n == 0) return -1;
        if (n > 0) return n;
        if (WSAGetLastError() == WSAEWOULDBLOCK) {
            if (timeout_ms >= 0 && GetTickCount64() >= deadline) return 0;
            Sleep(5);
            continue;
        }
        return -1;
    }
}
void netClose(socket_t sock) { closesocket(static_cast<SOCKET>(sock)); }
void netShutdownBoth(socket_t sock) { shutdown(static_cast<SOCKET>(sock), SD_BOTH); }

void localTime(std::time_t t, std::tm* out) {
    if (out == nullptr) return;
    localtime_s(out, &t);
}

bool openUrl(const std::string& url) {
    // 用 cmd 的 start 打开默认浏览器；成功与否交给系统
    const std::string cmd = "cmd /c start \"\" \"" + url + "\"";
    return std::system(cmd.c_str()) == 0;
}

bool makeExecutable(const std::string&) { return true; }  // Windows 不靠权限位

bool isatty_stdin() { return _isatty(_fileno(stdin)) != 0; }

std::string homeDir() {
    const char* p = std::getenv("USERPROFILE");
    return p ? p : "";
}

}  // namespace platform
}  // namespace agent

#else
// ===========================================================================
// POSIX 实现
// ===========================================================================
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>   // chmod（makeExecutable）
#include <sys/wait.h>
#include <unistd.h>

#include <cctype>
#include <chrono>
#include <map>
#include <ctime>
#include <cstdint>
#include <cerrno>
#include <algorithm>

extern char** environ;

namespace agent {
namespace platform {

struct ChildProcess::Impl {
    int pid = -1;
    int stdin_fd = -1;
    int stdout_fd = -1;
    bool exited = false;
};

ChildProcess::ChildProcess() : impl_(new Impl) {}
ChildProcess::~ChildProcess() {
    kill();
    if (impl_->stdin_fd >= 0) ::close(impl_->stdin_fd);
    if (impl_->stdout_fd >= 0) ::close(impl_->stdout_fd);
}

namespace {
bool shouldStrip(const std::string& name, const std::vector<std::string>& markers) {
    std::string upper;
    upper.reserve(name.size());
    for (char c : name) upper += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    for (const auto& m : markers) {
        std::string mu;
        for (char c : m) mu += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (!mu.empty() && upper.find(mu) != std::string::npos) return true;
    }
    return false;
}
}  // namespace

bool ChildProcess::spawn(const std::string& command, const std::vector<std::string>& args,
                         const std::map<std::string, std::string>& extra_env,
                         const std::string& cwd,
                         const std::vector<std::string>& env_strip_substrings,
                         std::string* error, const SandboxConfig* sandbox) {
    int in_pipe[2]{-1, -1};
    int out_pipe[2]{-1, -1};
    if (pipe(in_pipe) != 0 || pipe(out_pipe) != 0) {
        if (error) *error = "pipe 创建失败";
        return false;
    }

    const pid_t pid = fork();
    if (pid < 0) {
        if (error) *error = "fork 失败";
        ::close(in_pipe[0]); ::close(in_pipe[1]);
        ::close(out_pipe[0]); ::close(out_pipe[1]);
        return false;
    }
    if (pid == 0) {
        ::dup2(in_pipe[0], STDIN_FILENO);
        ::dup2(out_pipe[1], STDOUT_FILENO);
        ::dup2(out_pipe[1], STDERR_FILENO);
        ::close(in_pipe[0]); ::close(in_pipe[1]);
        ::close(out_pipe[0]); ::close(out_pipe[1]);
        setpgid(0, 0);
        if (!cwd.empty() && ::chdir(cwd.c_str()) != 0) _exit(126);
        // 沙箱：写只限工作目录/临时目录；strict 下启用失败就拒绝执行
        if (sandbox && sandbox->mode != SandboxMode::Off) {
            std::string sbxErr;
            if (!applySandbox(*sandbox, cwd, &sbxErr)) {
                const std::string msg = "[沙箱] 未能启用: " + sbxErr +
                                        (sandbox->mode == SandboxMode::Strict
                                             ? "；已按 strict 模式拒绝执行\n"
                                             : "；本次照常执行\n");
                const ssize_t ignored = ::write(STDERR_FILENO, msg.data(), msg.size());
                (void)ignored;
                if (sandbox->mode == SandboxMode::Strict) _exit(125);
            }
        }
        // 剥离敏感的继承环境变量，再注入额外变量
        if (!env_strip_substrings.empty() && environ) {
            std::vector<std::string> names;
            for (char** e = environ; *e; ++e) {
                const std::string kv = *e;
                const auto eq2 = kv.find('=');
                if (eq2 == std::string::npos) continue;
                const std::string name = kv.substr(0, eq2);
                if (shouldStrip(name, env_strip_substrings)) names.push_back(name);
            }
            for (const auto& n : names) ::unsetenv(n.c_str());
        }
        for (const auto& kv : extra_env) ::setenv(kv.first.c_str(), kv.second.c_str(), 1);

        std::vector<char*> argv;
        argv.push_back(const_cast<char*>(command.c_str()));
        for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        ::execvp(command.c_str(), argv.data());
        _exit(127);
    }

    ::close(in_pipe[0]);
    ::close(out_pipe[1]);
    setpgid(pid, pid);
    impl_->pid = pid;
    impl_->stdin_fd = in_pipe[1];
    impl_->stdout_fd = out_pipe[0];
    started_ = true;
    return true;
}

bool ChildProcess::writeStdin(const char* data, std::size_t len, std::string* error) {
    if (impl_->stdin_fd < 0) {
        if (error) *error = "stdin 已关闭";
        return false;
    }
    std::size_t sent = 0;
    while (sent < len) {
        const ssize_t n = ::write(impl_->stdin_fd, data + sent, len - sent);
        if (n <= 0) {
            if (error) *error = std::string("写入失败: ") + std::strerror(errno);
            return false;
        }
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

void ChildProcess::closeStdin() {
    if (impl_->stdin_fd >= 0) {
        ::close(impl_->stdin_fd);
        impl_->stdin_fd = -1;
    }
}

long ChildProcess::readSome(char* buffer, std::size_t capacity, int timeout_ms) {
    if (impl_->stdout_fd < 0) return -1;
    struct pollfd pfd {};
    pfd.fd = impl_->stdout_fd;
    pfd.events = POLLIN;
    const int pr = ::poll(&pfd, 1, timeout_ms);
    if (pr < 0) return -1;
    if (pr == 0) return 0;
    const ssize_t n = ::read(impl_->stdout_fd, buffer, capacity);
    if (n <= 0) return -1;
    return static_cast<long>(n);
}

void ChildProcess::kill() {
    if (impl_->pid > 0 && !impl_->exited) {
        ::kill(-impl_->pid, SIGKILL);
        int status = 0;
        ::waitpid(impl_->pid, &status, 0);
        impl_->exited = true;
    }
}

bool ChildProcess::running() const {
    if (impl_->pid <= 0 || impl_->exited) return false;
    int status = 0;
    const pid_t r = ::waitpid(impl_->pid, &status, WNOHANG);
    if (r == 0) return true;
    impl_->exited = true;
    return false;
}

int ChildProcess::waitExit(int timeout_ms) {
    if (impl_->pid <= 0) return -1;
    if (impl_->exited) return -1;
    int status = 0;
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(timeout_ms < 0 ? 0 : timeout_ms);
    while (true) {
        const pid_t r = ::waitpid(impl_->pid, &status, WNOHANG);
        if (r == impl_->pid) {
            impl_->exited = true;
            if (WIFEXITED(status)) return WEXITSTATUS(status);
            if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
            return -1;
        }
        if (r < 0) return -1;
        if (std::chrono::steady_clock::now() >= deadline) {
            int st2 = 0;
            const pid_t r2 = ::waitpid(impl_->pid, &st2, WNOHANG);
            if (r2 == impl_->pid) {
                impl_->exited = true;
                if (WIFEXITED(st2)) return WEXITSTATUS(st2);
                if (WIFSIGNALED(st2)) return 128 + WTERMSIG(st2);
            }
            return -1;
        }
        ::usleep(10 * 1000);
    }
}


bool netInit() { return true; }
void netShutdown() {}
std::string netLastError() { return std::strerror(errno); }
socket_t netListen(const std::string& host, int port, std::string* error) {
    const int s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) {
        if (error) *error = netLastError();
        return kInvalidSocket;
    }
    int one = 1;
    ::setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in addr {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    ::inet_pton(AF_INET, host.c_str(), &addr.sin_addr);
    if (::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        if (error) *error = netLastError();
        ::close(s);
        return kInvalidSocket;
    }
    if (::listen(s, 16) != 0) {
        if (error) *error = netLastError();
        ::close(s);
        return kInvalidSocket;
    }
    return s;
}
socket_t netAccept(socket_t listen_socket) {
    const int s = ::accept(listen_socket, nullptr, nullptr);
    return s < 0 ? kInvalidSocket : s;
}
int netSendAll(socket_t sock, const char* data, std::size_t len) {
    std::size_t sent = 0;
    while (sent < len) {
        const ssize_t n = ::send(sock, data + sent, len - sent, MSG_NOSIGNAL);
        if (n <= 0) return -1;
        sent += static_cast<std::size_t>(n);
    }
    return 0;
}
long netRecv(socket_t sock, char* buffer, std::size_t capacity, int timeout_ms) {
    struct pollfd pfd {};
    pfd.fd = sock;
    pfd.events = POLLIN;
    const int pr = ::poll(&pfd, 1, timeout_ms);
    if (pr < 0) return -1;
    if (pr == 0) return 0;
    const ssize_t n = ::read(sock, buffer, capacity);
    if (n <= 0) return -1;
    return static_cast<long>(n);
}
void netClose(socket_t sock) { ::close(sock); }
void netShutdownBoth(socket_t sock) { ::shutdown(sock, SHUT_RDWR); }

void localTime(std::time_t t, std::tm* out) {
    if (out == nullptr) return;
    localtime_r(&t, out);
}

bool makeExecutable(const std::string& path) {
    return ::chmod(path.c_str(), 0755) == 0;
}

bool openUrl(const std::string& url) {
#ifdef __APPLE__
    const std::string cmd = "open '" + url + "' >/dev/null 2>&1 &";
#else
    const std::string cmd = "xdg-open '" + url + "' >/dev/null 2>&1 &";
#endif
    return std::system(cmd.c_str()) == 0;
}

bool isatty_stdin() { return ::isatty(STDIN_FILENO) == 1; }

std::string homeDir() {
    const char* p = std::getenv("HOME");
    return p ? p : "";
}

}  // namespace platform
}  // namespace agent
#endif  // _WIN32
