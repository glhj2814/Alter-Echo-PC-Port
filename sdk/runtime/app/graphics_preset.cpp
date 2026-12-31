// the graphics preset of the settings, and the PC that Automatic goes by. The rules are in presets.cpp
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11_2.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <atomic>
#include <mutex>
#include <thread>

#include "app/app.h"
#include "core/log.h"
#include "gpu/backend.h"

namespace app {

using presets::Graphics;
using presets::Preset;

namespace {

std::mutex g_lock;
Graphics g_picked;  // Automatic's values at the last look
Preset g_picked_preset = Preset::Medium;
std::atomic<uint32_t> g_steady{0};  // Ultra's rate at the last look

// the card the renderers take: Windows' fastest. The device is made only for one the table does not have
void AskCard(presets::Pc& pc) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IDXGIFactory1> factory;
    ComPtr<IDXGIFactory6> ranked;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return;
    factory.As(&ranked);
    for (UINT i = 0; i < 16; i++) {
        ComPtr<IDXGIAdapter1> a;
        HRESULT hr = ranked ? ranked->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&a))
                            : factory->EnumAdapters1(i, &a);
        if (FAILED(hr)) return;
        DXGI_ADAPTER_DESC1 d{};
        if (FAILED(a->GetDesc1(&d)) || (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
        for (const wchar_t* c = d.Description; *c; c++) pc.card += *c < 0x80 ? char(*c) : '?';
        pc.memory = d.DedicatedVideoMemory;
        if (presets::KnownCard(pc.card)) return;
        ComPtr<ID3D11Device> dev;
        D3D_FEATURE_LEVEL got{};
        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
        if (FAILED(D3D11CreateDevice(a.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, levels, 4, D3D11_SDK_VERSION, &dev, &got, nullptr))) return;
        pc.level = int(got >> 12) * 10 + int(got >> 8 & 0xF);
        D3D11_FEATURE_DATA_D3D11_OPTIONS2 o{};
        dev->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS2, &o, sizeof(o));
        pc.integrated = o.UnifiedMemoryArchitecture;
        return;
    }
}

presets::Pc ThisPc() {
    static const presets::Pc machine = [] {
        presets::Pc pc;
        AskCard(pc);
        pc.threads = std::thread::hardware_concurrency();
        return pc;
    }();
    presets::Pc pc = machine;
    const Settings& s = Get();
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (GetMonitorInfoW(static_cast<HMONITOR>(FindMonitor(s.monitor)), &mi) &&
        ((EnumDisplaySettingsW(mi.szDevice, ENUM_REGISTRY_SETTINGS, &dm) && dm.dmPelsWidth) ||
         EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm))) {
        pc.width = dm.dmPelsWidth;
        pc.height = dm.dmPelsHeight;
        pc.hz = dm.dmDisplayFrequency;
    }
    if (s.width && s.height) {
        pc.width = s.width;
        pc.height = s.height;
    }
    if (s.renderer == Renderer::D3D12)
        for (RayTracing r : {s.ray_tracing, s.ray_shadows, s.ray_bounce, s.ray_glow}) pc.rays += uint32_t(r);
    // FSR 3 draws and traces fewer pixels than it shows
    if (const size_t up = size_t(s.upscaling); pc.rays && s.upscaling >= Upscaling::Fsr3Quality && up < size_t(kUpscalings)) {
        pc.width = uint32_t(float(pc.width) * kUpscalingPart[up]);
        pc.height = uint32_t(float(pc.height) * kUpscalingPart[up]);
    }
    return pc;
}

const presets::Extras& Have() {
    static const presets::Extras have = presets::Installed(ExeDir());
    return have;
}

presets::Aa CurrentAa() {
    const Settings& s = Get();
    return {s.msaa, s.msaa_alpha, s.msaa_shading, s.ssaa, uint32_t(s.post_aa)};
}
Graphics Current() {
    const Settings& s = Get();
    return {CurrentAa(), s.aniso, s.render_percent, s.fps_cap, s.custom_textures, s.hd_movies};
}

void Set(const Graphics& g) {
    Settings& s = Get();
    SetAa(g.aa);
    s.aniso = g.aniso;
    s.render_percent = g.render_percent;
    s.fps_cap = g.fps_cap;
    if (Have().textures) s.custom_textures = g.hd_textures;
    if (Have().movies) s.hd_movies = g.hd_movies;
}

}  // namespace

void SetAa(const presets::Aa& aa) {
    Settings& s = Get();
    s.msaa = aa.msaa;
    s.msaa_alpha = aa.alpha;
    s.msaa_shading = aa.shading;
    s.ssaa = aa.ssaa;
    s.post_aa = PostAA(aa.post);
}

int AaIndex() { return presets::AaIndex(CurrentAa()); }

void StepAa(int step) {
    const std::vector<presets::AaChoice>& list = presets::AaChoices();
    const int count = int(list.size());
    int i = AaIndex();
    if (i < 0) i = step > 0 ? count - 1 : 0;  // from a mix of the player's own to the first or the last
    do {
        i = (i + step + count) % count;
    } while (list[size_t(i)].aa.msaa > gpu::g_msaa_most || (list[size_t(i)].aa.shading && !gpu::g_msaa_shades));
    SetAa(list[size_t(i)].aa);
}

void ApplyPreset(Preset p) {
    std::lock_guard lock(g_lock);
    Get().preset = p;
    if (p == Preset::Custom) return;
    const presets::Pc pc = ThisPc();
    if (p == Preset::Ultra) {
        const uint32_t steady = presets::SteadyFps(pc);
        if (g_steady.exchange(steady) != steady)
            LOGR("Graphics preset: ultra, %u fps for %s at %ux%u and %u Hz (ray tracing %u of 8)", steady,
                 pc.card.empty() ? "an unknown card" : pc.card.c_str(), pc.width, pc.height, pc.hz, pc.rays);
    }
    if (p != Preset::Automatic) return Set(presets::Values(p));
    const presets::Pick pick = presets::Recommend(pc);
    g_picked = pick.graphics;
    g_picked_preset = pick.preset;
    Set(pick.graphics);
    LOGR("Graphics preset: automatic, %s for %s at %ux%u and %u Hz (%s, %u fps, render scale %u%%, ray tracing %u of 8)", presets::Key(pick.preset),
         pc.card.empty() ? "an unknown card" : pc.card.c_str(), pc.width, pc.height, pc.hz, pick.rule->id, pick.fps,
         pick.graphics.render_percent, pc.rays);
}

void RefreshPreset() {
    if (Preset p = Get().preset; p == Preset::Automatic || p == Preset::Ultra) ApplyPreset(p);
}

uint32_t SteadyRate() { return Get().preset == Preset::Ultra ? g_steady.load() : 0; }

Preset AutomaticPreset() {
    std::lock_guard lock(g_lock);
    return g_picked_preset;
}

Preset PresetOfFile(const std::string& key) { return presets::OfFile(key, Current(), Have()); }

// before a save
void CheckPreset() {
    Settings& s = Get();
    if (s.preset == Preset::Custom) return;
    std::lock_guard lock(g_lock);
    const Graphics want = s.preset == Preset::Automatic ? g_picked : presets::Values(s.preset);
    if (!presets::Same(Current(), want, Have())) s.preset = Preset::Custom;
}

}  // namespace app
