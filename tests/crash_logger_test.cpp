// Crashes on purpose: crash_logger_test <dir> <read|abort|overflow|thread|throw|none>
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <csignal>
#include <stdexcept>
#include <string>
#include <thread>
#include "../src/common/crash_logger.h"
static LONG WINAPI Next(EXCEPTION_POINTERS*) { std::puts("next handler ran"); std::fflush(stdout); return EXCEPTION_EXECUTE_HANDLER; }
#pragma clang diagnostic ignored "-Winfinite-recursion"
__declspec(noinline) int Recurse(volatile int n) { volatile char b[4096]; b[0] = char(n); return Recurse(n + 1) + b[0]; }
static void Read() { volatile int* p = reinterpret_cast<int*>(0x1234); std::printf("%d", *p); }
int main(int, char** v) {
    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    SetUnhandledExceptionFilter(Next);
    std::signal(SIGABRT, [](int) { std::puts("next handler ran"); std::fflush(stdout); });
    crashlog::Install(v[1], std::string(v[1]) + "/session.log");
    std::string m = v[2];
    if (m == "read") Read();
    if (m == "abort") std::abort();
    if (m == "overflow") return Recurse(0);
    if (m == "thread") std::thread(Read).join();
    if (m == "throw") throw std::runtime_error("x");
    return 0;
}
