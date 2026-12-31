// Loads the installed renderers' DLLs
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstring>
#include <iterator>
#include <mutex>

#include "app/app.h"
#include "core/log.h"
#include "gpu/backend_common.h"
#include "gpu/render_hooks.h"
#include "gpu/renderer_module.h"
#include "kernel/kernel.h"
#include "renderer_build.h"

namespace gpu {

namespace {

// the header variables the DLLs read: an inline one nothing here names would not be in the executable
[[gnu::used]] const void* const kShared[] = {&g_capture, &g_can_ray_trace, &g_temporal, &g_generating, &g_card_ms, &g_rays_lowered, &g_msaa_most, &g_msaa_shades,
                                            &g_render_hooks, &g_reversed_depth,
                                            &g_shader_hooks, &g_unseen};

struct Slot {
    std::once_flag opened;
    const RendererModule* module = nullptr;
    RendererState state = RendererState::Missing;
    std::once_flag asked;
    bool supported = false;
};
Slot g_slots[3];  // by app::Renderer

constexpr const wchar_t* kNames[] = {L"d3d11", L"d3d12", L"vulkan"};

std::filesystem::path ModuleFile(app::Renderer r) {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const wchar_t* name = kNames[size_t(r)];
    std::wstring file = std::filesystem::path(exe).stem().wstring() + L"_" + name + L".dll";
    return app::ExeDir() / "renderers" / name / file;
}

// never freed: its build threads and ImGui's functions may outlive the renderer
void Open(app::Renderer r, Slot& s) {
    std::filesystem::path file = ModuleFile(r);
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) return;
    s.state = RendererState::Broken;
    // no message box from Windows for a damaged file
    DWORD mode = 0;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS, &mode);
    HMODULE dll = LoadLibraryExW(file.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    DWORD error = GetLastError();
    SetThreadErrorMode(mode, nullptr);
    if (!dll) {
        LOGE("Renderer: %ls could not be loaded, error %lu", file.c_str(), error);
        return;
    }
    auto proc = reinterpret_cast<RendererModuleProc>(reinterpret_cast<void*>(GetProcAddress(dll, kRendererModuleProc)));
    const RendererModule* module = proc ? proc() : nullptr;
    if (!module || std::strcmp(module->build, XBE_RENDERER_BUILD) != 0) {
        LOGE("Renderer: %ls belongs to another version of the game", file.c_str());
        return;
    }
    if (module->complete && !module->complete()) {
        LOGE("Renderer: a file beside %ls is missing or damaged", file.c_str());
        return;
    }
    s.module = module;
    s.state = RendererState::Ready;
}

Slot& Get(app::Renderer r) {
    Slot& s = g_slots[size_t(r)];
    std::call_once(s.opened, [&] { Open(r, s); });
    return s;
}

}  // namespace

RendererState InstalledRenderer(app::Renderer r) { return Get(r).state; }

bool RendererOffered(app::Renderer r) {
    Slot& s = Get(r);
    if (!s.module) return false;
    std::call_once(s.asked, [&] { s.supported = s.module->supported(); });
    return s.supported;
}

app::Renderer Renderer(app::Renderer setting) {
    if (Get(setting).module) return setting;
    for (app::Renderer r : {app::Renderer::D3D12, app::Renderer::D3D11, app::Renderer::Vulkan}) {
        if (Get(r).module) return r;
    }
    return setting;
}

std::unique_ptr<Backend> CreateRenderer(app::Renderer setting) {
    const RendererModule* module = Get(Renderer(setting)).module;
    return std::unique_ptr<Backend>(module ? module->create() : nullptr);
}

}  // namespace gpu
