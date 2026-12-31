// the settings file beside the exe
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <sstream>

#include <toml++/toml.hpp>

#include "app/app.h"
#include "audio/audio.h"
#include "core/log.h"
#include "gpu/backend.h"

namespace app {

namespace {

constexpr uint32_t kSsaaMost = 200;

const char* kModes[] = {"fullscreen", "borderless", "windowed"};
// by Renderer
const char* kRenderers[] = {"d3d11", "d3d12", "vulkan"};

// settings files before the renderer key had direct3d = 11 or 12
Renderer ParseRenderer(const toml::table& t, Renderer fallback) {
    std::string name = t["renderer"].value_or(std::string());
    for (uint32_t i = 0; i < std::size(kRenderers); i++) {
        if (name == kRenderers[i]) return Renderer(i);
    }
    if (auto old = t["direct3d"].value<int64_t>()) return *old == 11 ? Renderer::D3D11 : Renderer::D3D12;
    return fallback;
}

// by PostAA
const char* kPostAA[] = {"off", "fxaa", "smaa"};
// by Upscaling
const char* kUpscaling[] = {"off", "fsr1", "fsr3_quality", "fsr3_balanced", "fsr3_performance", "fsr3_native"};
// by RayTracing
const char* kRayTracing[] = {"off", "low", "high", "path"};
constexpr std::pair<const char*, RayTracing Settings::*> kRaySettings[] = {
    {"ray_tracing", &Settings::ray_tracing},
    {"ray_traced_shadows", &Settings::ray_shadows},
    {"ray_traced_bounce_light", &Settings::ray_bounce},
    {"ray_traced_effect_light", &Settings::ray_glow}};

std::filesystem::path File() { return ExeDir() / kGame.settings; }

}  // namespace

// graphics_preset.cpp
presets::Preset PresetOfFile(const std::string& key);
void CheckPreset();

// Wine and Proton run Vulkan natively and Direct3D through a translation layer
Renderer DefaultRenderer() {
    static const Renderer renderer = [] {
        std::string first;
        std::ifstream(ExeDir() / "renderers" / "default.txt") >> first;
        for (uint32_t i = 0; i < std::size(kRenderers); i++) {
            if (first == kRenderers[i] && gpu::RendererOffered(Renderer(i))) return Renderer(i);
        }
        bool wine = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version");
        if (wine && gpu::RendererOffered(Renderer::Vulkan)) return Renderer::Vulkan;
        return gpu::RendererOffered(Renderer::D3D12) ? Renderer::D3D12 : gpu::Renderer(Renderer::D3D11);
    }();
    return renderer;
}

Settings& Get() {
    static Settings s;
    return s;
}

void Load() {
    Settings& s = Get();
    toml::table t;
    std::error_code ec;
    if (!std::filesystem::exists(File(), ec) && !ec) {  // a new player
        ApplyPreset(presets::Preset::Automatic);
        return;
    }
    try {
        t = toml::parse_file(File().string());
    } catch (...) {
        s.preset = presets::Preset::Custom;
        return;
    }
    s.monitor = t["monitor"].value_or(s.monitor);
    std::string mode = t["display_mode"].value_or(std::string(kModes[uint32_t(s.display_mode)]));
    for (uint32_t i = 0; i < 3; i++)
        if (mode == kModes[i]) s.display_mode = DisplayMode(i);
    s.width = t["width"].value_or(s.width);
    s.height = t["height"].value_or(s.height);
    s.render_percent = t["render_percent"].value_or(s.render_percent);
    s.fps_cap = t["fps_cap"].value_or(s.fps_cap);
    s.colour_blind = std::min(t["colour_blind"].value_or(s.colour_blind), 3u);
    s.vsync = t["vsync"].value_or(s.vsync);
    s.hdr_output = t["hdr_output"].value_or(s.hdr_output);
    s.msaa = std::min(t["msaa"].value_or(s.msaa), 8u);
    s.msaa_alpha = t["msaa_alpha"].value_or(s.msaa_alpha);
    s.msaa_shading = t["msaa_shading"].value_or(s.msaa_shading);
    s.ssaa = std::clamp(t["ssaa"].value_or(s.ssaa), 100u, kSsaaMost);
    std::string post = t["post_aa"].value_or(std::string(kPostAA[uint32_t(s.post_aa)]));
    for (uint32_t i = 0; i < std::size(kPostAA); i++)
        if (post == kPostAA[i]) s.post_aa = PostAA(i);
    std::string upscaling = t["upscaling"].value_or(std::string(kUpscaling[uint32_t(s.upscaling)]));
    for (uint32_t i = 0; i < std::size(kUpscaling); i++)
        if (upscaling == kUpscaling[i]) s.upscaling = Upscaling(i);
    if (upscaling == "fsr3") s.upscaling = Upscaling::Fsr3Quality;  // of a playtest build, before it had steps
    s.frame_generation = t["frame_generation"].value_or(s.frame_generation);
    for (auto [key, to] : kRaySettings) {
        std::string rays = t[key].value_or(std::string(kRayTracing[uint32_t(s.*to)]));
        for (uint32_t i = 0; i < std::size(kRayTracing); i++)
            if (rays == kRayTracing[i]) s.*to = RayTracing(i);
        if (s.*to == RayTracing::Path && to != &Settings::ray_bounce) s.*to = RayTracing::High;
    }
    s.aniso = t["anisotropic_filtering"].value_or(s.aniso);
    s.renderer = ParseRenderer(t, s.renderer);
    s.custom_textures = t["custom_textures"].value_or(s.custom_textures);
    s.hd_movies = t["hd_movies"].value_or(s.hd_movies);
    s.dump_textures = t["dump_textures"].value_or(s.dump_textures);
    s.texture_dump_format = std::min(t["texture_dump_format"].value_or(s.texture_dump_format), 1u);
    s.async_shaders = t["async_shaders"].value_or(s.async_shaders);
    s.mods = t["mods"].value_or(s.mods);
    s.join_ip = t["join_ip"].value_or(s.join_ip);
    s.pause_on_focus_loss = t["pause_on_focus_loss"].value_or(s.pause_on_focus_loss);
    s.audio_output = std::min(t["audio_output"].value_or(s.audio_output), audio::kOutputMono);
    for (const Option& o : kGame.options) {
        if (o.flag) *o.flag = t[o.key].value_or(*o.flag);
        else *o.value = t[o.key].value_or(*o.value);
    }
    if (kGame.load) kGame.load(&t);
    audio::SetOutputMode(s.audio_output);
    ApplyPreset(PresetOfFile(t["graphics_preset"].value_or(std::string())));
}

namespace {

toml::table Table() {
    const Settings& s = Get();
    toml::table t{{"monitor", s.monitor},
                  {"display_mode", kModes[uint32_t(s.display_mode)]},
                  {"width", int64_t(s.width)},
                  {"height", int64_t(s.height)},
                  {"render_percent", int64_t(s.render_percent)},
                  {"fps_cap", int64_t(s.fps_cap)},
                  {"colour_blind", int64_t(s.colour_blind)},
                  {"vsync", s.vsync},
                  {"hdr_output", s.hdr_output},
                  {"graphics_preset", presets::Key(s.preset)},
                  {"msaa", int64_t(s.msaa)},
                  {"msaa_alpha", s.msaa_alpha},
                  {"msaa_shading", s.msaa_shading},
                  {"ssaa", int64_t(s.ssaa)},
                  {"post_aa", kPostAA[uint32_t(s.post_aa)]},
                  {"upscaling", kUpscaling[uint32_t(s.upscaling)]},
                  {"frame_generation", s.frame_generation},
                  {"anisotropic_filtering", int64_t(s.aniso)},
                  {"renderer", kRenderers[uint32_t(s.renderer)]},
                  {"custom_textures", s.custom_textures},
                  {"hd_movies", s.hd_movies},
                  {"dump_textures", s.dump_textures},
                  {"texture_dump_format", int64_t(s.texture_dump_format)},
                  {"async_shaders", s.async_shaders},
                  {"mods", s.mods},
                  {"join_ip", s.join_ip},
                  {"pause_on_focus_loss", s.pause_on_focus_loss},
                  {"audio_output", int64_t(s.audio_output)}};
    for (auto [key, from] : kRaySettings) t.insert_or_assign(key, kRayTracing[uint32_t(s.*from)]);
    // a game setting under a runtime key is the one kept
    for (const Option& o : kGame.options) {
        if (o.flag) t.insert_or_assign(o.key, *o.flag);
        else t.insert_or_assign(o.key, int64_t(*o.value));
    }
    toml::table game;
    if (kGame.save) kGame.save(&game);
    for (const auto& [key, value] : game) t.insert_or_assign(key, value);
    return t;
}

}  // namespace

// written beside the real file and renamed over it, so a crash mid save keeps the old settings
void Save() {
    CheckPreset();
    std::filesystem::path tmp = File();
    tmp += ".tmp";
    std::ofstream f(tmp);
    f << Table() << "\n";
    f.close();
    if (f) MoveFileExW(tmp.c_str(), File().c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

void LogSettings() {
    std::ostringstream text;
    text << Table();
    std::istringstream lines(text.str());
    LOGR("Settings:");
    for (std::string line; std::getline(lines, line);)
        if (!line.empty()) LOGR("  %s", line.c_str());
}

Mode Desktop() {
    HMONITOR mon = MonitorFromWindow(static_cast<HWND>(Window()), MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (GetMonitorInfoW(mon, &mi) && EnumDisplaySettingsW(mi.szDevice, ENUM_REGISTRY_SETTINGS, &dm))
        return {dm.dmPelsWidth, dm.dmPelsHeight};
    return {uint32_t(GetSystemMetrics(SM_CXSCREEN)), uint32_t(GetSystemMetrics(SM_CYSCREEN))};
}

namespace {

BOOL CALLBACK AddMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM list) {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (!GetMonitorInfoW(monitor, &mi)) return TRUE;
    bool saved = EnumDisplaySettingsW(mi.szDevice, ENUM_REGISTRY_SETTINGS, &dm) && dm.dmPelsWidth;
    // a monitor that was only just plugged in has no saved mode
    if (!saved && !EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm)) return TRUE;
    Monitor m{{}, 0, {dm.dmPelsWidth, dm.dmPelsHeight}, (mi.dwFlags & MONITORINFOF_PRIMARY) != 0};
    for (const wchar_t* c = mi.szDevice; *c; c++) m.device += char(*c);
    m.number = std::atoi(m.device.c_str() + m.device.find_last_not_of("0123456789") + 1);
    reinterpret_cast<std::vector<Monitor>*>(list)->push_back(m);
    return TRUE;
}

struct MonitorSearch {
    std::wstring device;
    HMONITOR found;
};

BOOL CALLBACK MatchMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM param) {
    MonitorSearch& search = *reinterpret_cast<MonitorSearch*>(param);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(monitor, &mi) || search.device != mi.szDevice) return TRUE;
    search.found = monitor;
    return FALSE;
}

}  // namespace

std::vector<Monitor> Monitors() {
    std::vector<Monitor> list;
    EnumDisplayMonitors(nullptr, nullptr, AddMonitor, LPARAM(&list));
    if (list.empty()) list.push_back({"", 1, Desktop(), true});
    std::sort(list.begin(), list.end(), [](const Monitor& a, const Monitor& b) { return a.number < b.number; });
    return list;
}

void* FindMonitor(const std::string& device) {
    MonitorSearch search{std::wstring(device.begin(), device.end()), nullptr};
    if (!device.empty()) EnumDisplayMonitors(nullptr, nullptr, MatchMonitor, LPARAM(&search));
    return search.found ? search.found : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
}

Mode Output() {
    const Settings& s = Get();
    if (s.width && s.height) return {s.width, s.height};
    return Desktop();
}

// Output for every frame: the desktop mode lookup reads the registry, so it runs again only when the resolution
// setting or the window's monitor changes
Mode CachedOutput() {
    struct Key {
        uint32_t width;
        uint32_t height;
        HMONITOR monitor;
        bool operator==(const Key&) const = default;
    };
    static std::mutex lock;
    static Key key{};
    static Mode mode{};
    const Settings& s = Get();
    Key now{s.width, s.height, MonitorFromWindow(static_cast<HWND>(Window()), MONITOR_DEFAULTTOPRIMARY)};
    std::lock_guard<std::mutex> guard(lock);
    if (!(now == key) || !mode.height) {
        key = now;
        mode = Output();
    }
    return mode;
}

// asked per frame and per HUD quad: CachedOutput costs a monitor lookup, the registry only on a change
bool Widescreen() {
    Mode m = CachedOutput();
    return m.width * 2 >= m.height * 3;  // 3:2 or wider
}

float FrameAspect() {
    if (kGame.frame_aspect) return kGame.frame_aspect();
    return Widescreen() ? 16.0f / 9.0f : 4.0f / 3.0f;
}

bool Fsr3() { return Get().upscaling >= Upscaling::Fsr3Quality && (gpu::g_temporal & gpu::kCanFsr3); }

Upscaling UsedUpscaling() { return Fsr3() ? Get().upscaling : std::min(Get().upscaling, Upscaling::Fsr1); }

void StepUpscaling(int step) {
    const int n = int(gpu::g_temporal & gpu::kCanFsr3 ? kUpscalings : kUpscalingsPlain);
    Get().upscaling = Upscaling(((int(UsedUpscaling()) + step) % n + n) % n);
    RefreshPreset();  // Automatic and Ultra aim at a rate that holds with it
}

float RenderScale(uint32_t guest_height) {
    const Settings& s = Get();
    // both together no further than either goes alone: twice the output a side is four times its pixels
    uint32_t percent = std::min(s.render_percent * s.ssaa / 100, std::max(s.render_percent, kSsaaMost));
    if (Fsr3()) percent = 100;
    float h = CachedOutput().height * (percent / 100.0f);
    return guest_height ? std::max(h / guest_height, 0.1f) : 1.0f;
}

}  // namespace app
