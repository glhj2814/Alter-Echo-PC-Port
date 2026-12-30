// The game still parses the developers' launch arguments (sub_000164F0), but the released main() hands it none. Here it
// gets what follows --game on the command line, for example:  AlterEcho.exe --game -nomovies L04_A2
// A bare word is the level Start Game opens; docs/architecture_map.md lists the flags.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <string>
#include <vector>

#include "core/log.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

#pragma comment(lib, "shell32.lib")

static std::vector<std::string> GameArgs() {
    std::vector<std::string> out;
    int n = 0;
    LPWSTR* all = CommandLineToArgvW(GetCommandLineW(), &n);
    bool on = false;
    for (int i = 1; all && i < n; i++) {
        std::wstring w = all[i];
        if (on && w.size() < 63) {  // the game copies a level name to 64 bytes
            std::string s;
            for (wchar_t c : w) s += c < 128 ? char(c) : '?';
            out.push_back(s);
        }
        if (w == L"--game") on = true;
    }
    LocalFree(all);
    return out;
}

X86_EXTERN_FUNC(__imp__sub_000164F0);
// thiscall (int argc, char** argv)
X86_FUNC(sub_000164F0) {
    std::vector<std::string> args = GameArgs();
    if (!args.empty()) {
        uint32_t size = uint32_t(args.size() + 2) * 4, text = size;
        for (auto& s : args) size += uint32_t(s.size()) + 1;
        uint32_t block = mem::AllocSystem(size);
        kernel::W32(block, kernel::R32(kernel::R32(ctx.esp + 8)));  // argv[0]
        for (size_t i = 0; i < args.size(); i++) {
            std::memcpy(base + block + text, args[i].c_str(), args[i].size() + 1);
            kernel::W32(block + 4 + uint32_t(i) * 4, block + text);
            text += uint32_t(args[i].size()) + 1;
            LOGR("Game argument: %s", args[i].c_str());
        }
        kernel::W32(block + 4 + uint32_t(args.size()) * 4, 0);
        kernel::W32(ctx.esp + 4, uint32_t(args.size()) + 1);
        kernel::W32(ctx.esp + 8, block);
    }
    __imp__sub_000164F0(ctx, base);
}
