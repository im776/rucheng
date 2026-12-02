// 仅用于 Linux 上的语法检查：补 MSVC CRT 才有的声明
#pragma once
#include <ctime>
#include <cstdio>

inline int _isatty(int fd) { return fd; }
inline int _fileno(std::FILE* f) { return f ? 0 : 0; }
inline int localtime_s(std::tm* out, const std::time_t* t) {
    if (out == nullptr || t == nullptr) return 1;
    *out = *std::localtime(t);
    return 0;
}
