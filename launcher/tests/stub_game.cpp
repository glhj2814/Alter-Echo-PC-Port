// Stands in for AlterEcho.exe: writes its command line and folder to stub_ran.txt beside itself, then ends with the
// code in stub_exit.txt after the milliseconds in stub_wait.txt.
#include <windows.h>

#include <cstdio>
#include <string>

static int Number(const std::wstring& path) {
    int n = 0;
    if (FILE* f = _wfopen(path.c_str(), L"r")) {
        if (fscanf(f, "%i", &n) != 1) n = 0;
        fclose(f);
    }
    return n;
}

int main() {
    wchar_t p[MAX_PATH], cwd[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    GetCurrentDirectoryW(MAX_PATH, cwd);
    std::wstring dir(p);
    dir.resize(dir.rfind(L'\\') + 1);
    if (FILE* f = _wfopen((dir + L"stub_ran.txt").c_str(), L"w, ccs=UTF-8")) {
        fwprintf(f, L"%ls\n%ls\n", GetCommandLineW(), cwd);
        fclose(f);
    }
    Sleep(DWORD(Number(dir + L"stub_wait.txt")));
    return Number(dir + L"stub_exit.txt");
}
