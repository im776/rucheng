// 仅用于在 Linux 上对 Windows 分支做语法/类型检查的桩头文件。
// 不参与任何实际构建，也不代表真实 Win32 SDK。
#pragma once

// ---- 基础类型 ----
using BOOL = int;
using DWORD = unsigned long;
using ULONG = unsigned long;
using UINT = unsigned int;
using LONG = long;
using ULONGLONG = unsigned long long;
using LPVOID = void*;
using LPCVOID = const void*;
using LPCSTR = const char*;
using LPSTR = char*;
using LPCH = char*;
using LPHANDLE = void**;
using SIZE_T = unsigned long long;
using WPARAM = unsigned long long;
using LPARAM = long long;
using UINT_PTR = unsigned long long;
using u_short = unsigned short;

using HANDLE = void*;
using PHANDLE = HANDLE*;
using HLOCAL = void*;

constexpr BOOL TRUE = 1;
constexpr BOOL FALSE = 0;
constexpr DWORD STILL_ACTIVE = 259;
constexpr DWORD WAIT_OBJECT_0 = 0;
constexpr DWORD INFINITE = 0xFFFFFFFF;
constexpr DWORD CTRL_C_EVENT = 0;
constexpr DWORD CTRL_BREAK_EVENT = 1;
constexpr DWORD CTRL_CLOSE_EVENT = 2;
constexpr DWORD HANDLE_FLAG_INHERIT = 0x00000001;
constexpr DWORD FORMAT_MESSAGE_ALLOCATE_BUFFER = 0x00000100;
constexpr DWORD FORMAT_MESSAGE_FROM_SYSTEM = 0x00001000;
constexpr DWORD STARTF_USESTDHANDLES = 0x00000100;
constexpr DWORD CREATE_NEW_PROCESS_GROUP = 0x00000200;

struct SECURITY_ATTRIBUTES {
    DWORD nLength;
    LPVOID lpSecurityDescriptor;
    BOOL bInheritHandle;
};

struct STARTUPINFOA {
    DWORD cb;
    LPSTR lpReserved;
    LPSTR lpDesktop;
    LPSTR lpTitle;
    DWORD dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
    unsigned short wShowWindow, cbReserved2;
    unsigned char* lpReserved2;
    HANDLE hStdInput;
    HANDLE hStdOutput;
    HANDLE hStdError;
};

struct PROCESS_INFORMATION {
    HANDLE hProcess;
    HANDLE hThread;
    DWORD dwProcessId;
    DWORD dwThreadId;
};

// ---- 函数声明（签名与 Win32 一致，便于检查我们的用法）----
BOOL CreatePipe(PHANDLE, PHANDLE, SECURITY_ATTRIBUTES*, DWORD);
BOOL SetHandleInformation(HANDLE, DWORD, DWORD);
BOOL CreateProcessA(LPCSTR, LPSTR, SECURITY_ATTRIBUTES*, SECURITY_ATTRIBUTES*, BOOL, DWORD,
                    LPVOID, LPCSTR, STARTUPINFOA*, PROCESS_INFORMATION*);
BOOL CloseHandle(HANDLE);
BOOL WriteFile(HANDLE, LPCVOID, DWORD, DWORD*, void*);
BOOL ReadFile(HANDLE, LPVOID, DWORD, DWORD*, void*);
BOOL PeekNamedPipe(HANDLE, LPVOID, DWORD, DWORD*, DWORD*, DWORD*);
BOOL GetExitCodeProcess(HANDLE, DWORD*);
BOOL TerminateProcess(HANDLE, UINT);
DWORD WaitForSingleObject(HANDLE, DWORD);
ULONGLONG GetTickCount64();
LPCH GetEnvironmentStringsA();
BOOL FreeEnvironmentStringsA(LPCH);
DWORD FormatMessageA(DWORD, LPCVOID, DWORD, DWORD, LPSTR, DWORD, void*);
HLOCAL LocalFree(HLOCAL);
DWORD GetLastError();

#define WINAPI
#define MAKEWORD(a, b) ((unsigned short)(((a) & 0xff) | (((b) & 0xff) << 8)))
void Sleep(DWORD);
BOOL SetConsoleCtrlHandler(BOOL (*)(DWORD), BOOL);
