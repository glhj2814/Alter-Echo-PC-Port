#include "crash_logger.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace crashlog {
namespace {

std::filesystem::path g_dir;
std::string g_log;
LPTOP_LEVEL_EXCEPTION_FILTER g_next = nullptr;
void (*g_next_abort)(int) = nullptr;
std::atomic<bool> g_written{false};

struct Job {
    DWORD thread_id;
    HANDLE thread;
    CONTEXT context;
    EXCEPTION_RECORD record;
    bool has_record;
};

const char* CodeName(DWORD code) {
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION: return "access violation";
        case EXCEPTION_STACK_OVERFLOW: return "stack overflow";
        case EXCEPTION_ILLEGAL_INSTRUCTION: return "illegal instruction";
        case EXCEPTION_INT_DIVIDE_BY_ZERO: return "integer divide by zero";
        case EXCEPTION_BREAKPOINT: return "breakpoint";
        case EXCEPTION_IN_PAGE_ERROR: return "in-page error";
        case 0xE06D7363: return "uncaught C++ exception";
        default: return "exception";
    }
}

// module file name and offset only: a full path would carry the user's folder names
void PrintAddress(FILE* f, DWORD64 a) {
    HMODULE m = nullptr;
    wchar_t path[MAX_PATH] = L"";
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(a), &m) &&
        GetModuleFileNameW(m, path, MAX_PATH)) {
        const wchar_t* name = std::wcsrchr(path, L'\\');
        std::fprintf(f, "%ls+0x%llX", name ? name + 1 : path, a - reinterpret_cast<DWORD64>(m));
    } else {
        std::fprintf(f, "0x%016llX", a);
    }
    alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256] = {};
    auto* s = reinterpret_cast<SYMBOL_INFO*>(buf);
    s->SizeOfStruct = sizeof(SYMBOL_INFO);
    s->MaxNameLen = 255;
    DWORD64 off = 0;
    if (SymFromAddr(GetCurrentProcess(), a, &off, s)) std::fprintf(f, "  %s+0x%llX", s->Name, off);
}

void PrintStack(FILE* f, const Job& job) {
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS);
    SymInitialize(GetCurrentProcess(), nullptr, TRUE);
    CONTEXT c = job.context;
    STACKFRAME64 s{};
    s.AddrPC = {c.Rip, 0, AddrModeFlat};
    s.AddrFrame = {c.Rbp, 0, AddrModeFlat};
    s.AddrStack = {c.Rsp, 0, AddrModeFlat};
    std::fprintf(f, "\nStack\n");
    for (int i = 0; i < 64; i++) {
        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, GetCurrentProcess(), job.thread, &s, &c, nullptr,
                         SymFunctionTableAccess64, SymGetModuleBase64, nullptr) || !s.AddrPC.Offset)
            break;
        std::fprintf(f, "  %2d ", i);
        PrintAddress(f, s.AddrPC.Offset);
        std::fputc('\n', f);
    }
}

// the PC's specs from the log's opening lines (LogSystem): the tail below misses them after a long session
void PrintSpecs(FILE* f) {
    HANDLE h = CreateFileA(g_log.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    static char buf[4097];
    DWORD n = 0;
    ReadFile(h, buf, sizeof(buf) - 1, &n, nullptr);
    CloseHandle(h);
    buf[n] = 0;
    std::fprintf(f, "\nPC specs\n");
    for (char* line = buf; *line;) {
        size_t len = std::strcspn(line, "\r\n");
        char* next = line + len + (line[len] ? 1 : 0);
        line[len] = 0;
        for (const char* key : {"] OS: ", "] CPU: ", "] RAM: ", "] GPU ", "] Main screen: ", "] Desktop: "})
            if (const char* at = std::strstr(line, key)) {
                std::fprintf(f, "  %s\n", at + 2);
                break;
            }
        line = next;
    }
}

// text without the folders in it, of a path only the last name stays: a report must not tell where the player keeps things.
// No memory of its own: the heap may be what broke
void PrintWithoutFolders(FILE* f, const char* text, size_t n) {
    auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
    for (size_t i = 0; i < n; i++) {
        const bool path = i + 2 < n && letter(text[i]) && (!i || !letter(text[i - 1])) && text[i + 1] == ':' &&
                          (text[i + 2] == '\\' || text[i + 2] == '/');
        if (path) {
            for (size_t k = i + 2; k < n && !std::strchr("\r\n\"<>|*?", text[k]); k++) {
                if (text[k] == '\\' || text[k] == '/') i = k;
            }
            std::fputs("<folder>", f);
        }
        std::fputc(text[i], f);
    }
}

void PrintLogTail(FILE* f) {
    HANDLE h = CreateFileA(g_log.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    static char buf[32768];
    LARGE_INTEGER size{}, at{};
    GetFileSizeEx(h, &size);
    at.QuadPart = size.QuadPart > LONGLONG(sizeof(buf)) ? size.QuadPart - LONGLONG(sizeof(buf)) : 0;
    SetFilePointerEx(h, at, nullptr, FILE_BEGIN);
    DWORD n = 0;
    ReadFile(h, buf, sizeof(buf), &n, nullptr);
    CloseHandle(h);
    std::fprintf(f, "\nEnd of the session log\n");
    PrintWithoutFolders(f, buf, n);
}

DWORD WINAPI WriteReport(void* p) {
    const Job& job = *static_cast<Job*>(p);
    std::filesystem::path dir = g_dir / L"CrashLogs";
    CreateDirectoryW(dir.c_str(), nullptr);
    SYSTEMTIME t;
    GetSystemTime(&t);
    wchar_t name[96];
    swprintf(name, 96, L"crash_%04u%02u%02u_%02u%02u%02u_%lu.txt", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
             t.wSecond, GetCurrentProcessId());
    FILE* f = _wfopen((dir / name).c_str(), L"wb");
    if (!f) return 1;
    std::fprintf(f, "Alter Echo PC port crash report\nTime (UTC): %04u-%02u-%02u %02u:%02u:%02u\nBuilt: %s %s\n", t.wYear,
                 t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, __DATE__, __TIME__);
    if (job.has_record) {
        const EXCEPTION_RECORD& r = job.record;
        std::fprintf(f, "Error: %s (0x%08lX)\nAt: ", CodeName(r.ExceptionCode), r.ExceptionCode);
        PrintAddress(f, reinterpret_cast<DWORD64>(r.ExceptionAddress));
        if (r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r.NumberParameters >= 2)
            std::fprintf(f, "\nAccess: %s 0x%016llX", r.ExceptionInformation[0] == 1   ? "write to"
                                                       : r.ExceptionInformation[0] == 8 ? "execute at"
                                                                                        : "read from",
                         (unsigned long long)r.ExceptionInformation[1]);
    } else {
        std::fprintf(f, "Error: abort");
    }
    std::fprintf(f, "\nThread: %lu\n", job.thread_id);
    PrintSpecs(f);
    const CONTEXT& c = job.context;
    std::fprintf(f, "\nRegisters\n");
    std::fprintf(f, "  rax %016llX rbx %016llX rcx %016llX rdx %016llX\n", c.Rax, c.Rbx, c.Rcx, c.Rdx);
    std::fprintf(f, "  rsi %016llX rdi %016llX rbp %016llX rsp %016llX\n", c.Rsi, c.Rdi, c.Rbp, c.Rsp);
    std::fprintf(f, "  r8  %016llX r9  %016llX r10 %016llX r11 %016llX\n", c.R8, c.R9, c.R10, c.R11);
    std::fprintf(f, "  r12 %016llX r13 %016llX r14 %016llX r15 %016llX\n", c.R12, c.R13, c.R14, c.R15);
    std::fprintf(f, "  rip %016llX flags %08lX\n", c.Rip, c.EFlags);
    std::fflush(f);  // kept even if the walk below fails
    PrintLogTail(f);
    std::fflush(f);
    PrintStack(f, job);
    std::fclose(f);
    return 0;
}

// on its own thread: a stack overflow leaves the crashed one no room
void Report(EXCEPTION_POINTERS* e) {
    if (g_written.exchange(true)) return;
    static Job job;
    job.thread_id = GetCurrentThreadId();
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &job.thread, 0, FALSE,
                    DUPLICATE_SAME_ACCESS);
    if (e) {
        job.context = *e->ContextRecord;
        job.record = *e->ExceptionRecord;
        job.has_record = true;
    } else {
        RtlCaptureContext(&job.context);
    }
    if (HANDLE h = CreateThread(nullptr, 0, WriteReport, &job, 0, nullptr)) {
        WaitForSingleObject(h, 15000);
        CloseHandle(h);
    }
}

LONG WINAPI Filter(EXCEPTION_POINTERS* e) {
    Report(e);
    return g_next ? g_next(e) : EXCEPTION_CONTINUE_SEARCH;
}

void OnAbort(int sig) {
    Report(nullptr);
    if (g_next_abort && g_next_abort != SIG_DFL && g_next_abort != SIG_IGN) g_next_abort(sig);
}

}  // namespace

void Install(const std::filesystem::path& dir, const std::string& log_file) {
    g_dir = dir;
    g_log = log_file;
    g_next = SetUnhandledExceptionFilter(Filter);
    g_next_abort = std::signal(SIGABRT, OnAbort);
    if (g_next_abort == SIG_ERR) g_next_abort = nullptr;
    ULONG guarantee = 32768;
    SetThreadStackGuarantee(&guarantee);
}

void PushPending(const std::filesystem::path& dir) {
    std::error_code ec;
    auto script = dir / L"tools" / L"push_crash_logs.ps1";
    if (!std::filesystem::exists(dir / L"crash_upload.json", ec) || !std::filesystem::exists(script, ec)) return;
    wchar_t system[MAX_PATH];
    GetSystemDirectoryW(system, MAX_PATH);
    std::wstring exe = std::wstring(system) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    std::wstring cmd = L"\"" + exe + L"\" -NoProfile -NonInteractive -ExecutionPolicy RemoteSigned -File \"" +
                       script.wstring() + L"\" -Push";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

}  // namespace crashlog
