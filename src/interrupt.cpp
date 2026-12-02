#include "agent/interrupt.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace agent {

volatile std::sig_atomic_t g_interrupted = 0;

namespace {
BOOL WINAPI consoleCtrlHandler(DWORD type) {
    switch (type) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
            g_interrupted = 1;
            return TRUE;
        default:
            return FALSE;
    }
}
}  // namespace

void installInterruptHandler() { SetConsoleCtrlHandler(consoleCtrlHandler, TRUE); }

void clearInterrupt() { g_interrupted = 0; }

}  // namespace agent

#else

namespace agent {

volatile std::sig_atomic_t g_interrupted = 0;

namespace {
void onSignal(int) { g_interrupted = 1; }
}  // namespace

void installInterruptHandler() { std::signal(SIGINT, onSignal); }

void clearInterrupt() { g_interrupted = 0; }

}  // namespace agent

#endif  // _WIN32
