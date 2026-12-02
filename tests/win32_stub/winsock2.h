// 语法检查用桩头文件（非真实 Winsock SDK）
#pragma once
#include "windows.h"

using SOCKET = UINT_PTR;
constexpr SOCKET INVALID_SOCKET = static_cast<SOCKET>(~0ull);
constexpr int AF_INET = 2;
constexpr int SOCK_STREAM = 1;
constexpr int IPPROTO_TCP = 6;
constexpr int SOL_SOCKET = 0xffff;
constexpr int SO_REUSEADDR = 0x0004;
constexpr int SD_BOTH = 2;
constexpr int WSAEWOULDBLOCK = 10035;

struct sockaddr {
    unsigned short sa_family;
    char sa_data[14];
};

struct in_addr {
    unsigned long s_addr;
};

struct sockaddr_in {
    unsigned short sin_family;
    unsigned short sin_port;
    in_addr sin_addr;
    char sin_zero[8];
};

struct WSADATA {
    unsigned short wVersion;
    char padding[510];
};

int WSAStartup(unsigned short, WSADATA*);
int WSACleanup();
int WSAGetLastError();
SOCKET socket(int, int, int);
int bind(SOCKET, const sockaddr*, int);
int listen(SOCKET, int);
SOCKET accept(SOCKET, sockaddr*, int*);
int send(SOCKET, const char*, int, int);
int recv(SOCKET, char*, int, int);
int closesocket(SOCKET);
int shutdown(SOCKET, int);
int setsockopt(SOCKET, int, int, const char*, int);
int inet_pton(int, const char*, void*);
unsigned short htons(unsigned short);
