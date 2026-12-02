#pragma once
#include <csignal>

namespace agent {

// 全局中断标志：SIGINT 置位后，curl 传输与子进程会被主动中止
extern volatile std::sig_atomic_t g_interrupted;

void installInterruptHandler();
void clearInterrupt();

}  // namespace agent
