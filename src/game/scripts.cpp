// The level files carry their scripts as relocatable DLLs, which the game copies to its heap and relocates there. Their
// code is recompiled for one fixed address each, so the loader (sub_0011D860) is given that address instead. The
// addresses come from the player's game files: the game code DLL built from them has the table (src/code/script_table.cpp).
#include "core/log.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "scripts.h"
#include "xdk/hle.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <span>

namespace {

struct ScriptSlot {  // as script_image writes it to script_table.h
    uint32_t time, address, size;
};
std::span<const ScriptSlot> g_scripts;  // by build time

template <typename T>
const T* FromCode(const char* name) {
    HMODULE code = GetModuleHandleW(L"AlterEcho.dll");
    return code ? reinterpret_cast<const T*>(GetProcAddress(code, name)) : nullptr;
}

}  // namespace

namespace scripts {

// not memory the console's game would have used: its own copy stays on its heap
void Reserve() {
    auto* base = FromCode<uint32_t>("ScriptBase");
    auto* end = FromCode<uint32_t>("ScriptEnd");
    auto* count = FromCode<uint32_t>("ScriptCount");
    auto* slots = FromCode<const ScriptSlot*>("Scripts");
    if (!base || !end || !count || !slots) {
        LOGE("AlterEcho.dll has no script table, delete it so the next start builds it again");
        return;
    }
    g_scripts = {*slots, *count};
    mem::ReserveImage(*base, *end - *base);
    mem::LeaveOut(*end - *base);
}

}  // namespace scripts

// after 0x11DA71 worked out the load address: ebp is the module, which starts with the DLL's file header
void PlaceScript(X86Context& ctx, uint8_t*) {
    uint32_t time = kernel::R32(ctx.ebp + 4);
    auto s = std::lower_bound(g_scripts.begin(), g_scripts.end(), time,
                              [](const ScriptSlot& a, uint32_t t) { return a.time < t; });
    if (s == g_scripts.end() || s->time != time) {
        LOGE("script with build time %08X is not in this build", time);
        return;
    }
    ctx.eax = s->address;
}
