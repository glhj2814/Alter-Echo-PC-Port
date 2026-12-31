// Crashes on purpose: crash_logger_test <dir> <read|abort|overflow|thread|throw|none|specs>
// specs: exits with 0 when the report names the PC although the log has grown past its tail
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <csignal>
#include <stdexcept>
#include <string>
#include <thread>
#include "../src/common/crash_logger.h"
static LONG WINAPI Next(EXCEPTION_POINTERS*) { std::puts("next handler ran"); std::fflush(stdout); return EXCEPTION_EXECUTE_HANDLER; }
#pragma clang diagnostic ignored "-Winfinite-recursion"
__declspec(noinline) int Recurse(volatile int n) { volatile char b[4096]; b[0] = char(n); return Recurse(n + 1) + b[0]; }
static void Read() { volatile int* p = reinterpret_cast<int*>(0x1234); std::printf("%d", *p); }
static std::filesystem::path g_specs;
static LONG WINAPI CheckSpecs(EXCEPTION_POINTERS*) {
    for (const auto& e : std::filesystem::directory_iterator(g_specs / "CrashLogs")) {
        std::ifstream in(e.path(), std::ios::binary);
        std::string t((std::istreambuf_iterator<char>(in)), {});
        for (const char* want : {"\n  OS: Windows Test\n", "\n  CPU: Test CPU (8 threads)\n", "\n  RAM: 16.0 GB\n", "\n  GPU 1: Test GPU (primary)\n",
                                 " in <folder>\\game.iso, sha1 0"})
            if (t.find(want) == std::string::npos) { std::printf("missing:%s", want); std::fflush(stdout); ExitProcess(1); }
        if (t.find("Secret") != std::string::npos) { std::puts("the path is in the report"); std::fflush(stdout); ExitProcess(1); }
        ExitProcess(0);
    }
    std::puts("no report"); std::fflush(stdout);
    ExitProcess(1);
}
int main(int, char** v) {
    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    SetUnhandledExceptionFilter(std::string(v[2]) == "specs" ? CheckSpecs : Next);
    std::signal(SIGABRT, [](int) { std::puts("next handler ran"); std::fflush(stdout); });
    crashlog::Install(v[1], std::string(v[1]) + "/session.log");
    std::string m = v[2];
    if (m == "specs") {
        g_specs = v[1];
        std::filesystem::remove_all(g_specs / "CrashLogs");
        std::filesystem::create_directories(g_specs);
        std::ofstream log(g_specs / "session.log", std::ios::binary);
        log << "[    0.001] Game, 2026-12-31\n[    0.001] Path: C:\\Users\\Secret\n[    0.001] OS: Windows Test\n"
               "[    0.001] CPU: Test CPU (8 threads)\n[    0.001] RAM: 16.0 GB\n[    0.001] GPU 1: Test GPU (primary)\n";
        for (int i = 0; i < 2000; i++) log << "[    1.000] a later line of the session\n";
        log << "[    2.000] Game: default.xbe in C:\\Users\\Secret\\My games\\game.iso, sha1 0\n";
        log.close();
        Read();
    }
    if (m == "read") Read();
    if (m == "abort") std::abort();
    if (m == "overflow") return Recurse(0);
    if (m == "thread") std::thread(Read).join();
    if (m == "throw") throw std::runtime_error("x");
    return 0;
}
