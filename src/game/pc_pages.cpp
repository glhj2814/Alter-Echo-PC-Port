// What the PC Settings pages hold. A new category is a table of rows here and its line in kMainRows; pc_menu.cpp needs
// no change. The settings are the F10 panel's own (app::Settings), kept in the settings file by app::Save.
#include "game/pc_menu.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iterator>
#include <map>
#include <mutex>
#include <vector>

#include "app/app.h"
#include "app/panel.h"
#include "audio/audio.h"
#include "common/keyboard.h"
#include "common/options.h"
#include "core/input.h"
#include "core/log.h"
#include "gpu/backend.h"
#include "gpu/movies.h"

namespace gpu {
bool HdrOn();  // gpu/backend_common.h: the display shows HDR now
}

namespace pcmenu {
namespace {

using app::panel::Wrap;

std::string Size(app::Mode m) { return std::to_string(m.width) + "x" + std::to_string(m.height); }

// ---- the window: monitor, display mode and resolution are chosen together, applied, and kept only when confirmed

struct Window {
    std::string monitor;
    app::DisplayMode mode;
    uint32_t width, height;  // 0 follows the desktop
    bool operator==(const Window&) const = default;
};
Window g_chosen, g_before;
bool g_choosing = false;  // g_chosen differs from what is on screen
constexpr int kKeepSeconds = 15;

Window Current() {
    const app::Settings& s = app::Get();
    return {s.monitor, s.display_mode, s.width, s.height};
}
Window Chosen() { return g_choosing ? g_chosen : Current(); }

void Choose(const Window& w) {
    g_chosen = w;
    g_choosing = !(w == Current());
}

// not saved: a start after a crash or a closed window has the old values
void Apply(const Window& w) {
    app::Settings& s = app::Get();
    {
        std::lock_guard lock(app::UiLock());  // the window thread copies the name under it
        s.monitor = w.monitor;
    }
    s.display_mode = w.mode;
    s.width = w.width;
    s.height = w.height;
    app::RefreshPreset();
    app::ApplyDisplay();
}

void Keep() {
    app::Save();
    LOGR("PC settings: window settings kept");
}
void PutBack() {
    Apply(g_before);
    app::Save();
    LOGR("PC settings: window settings put back");
}
void Try(const Window& w) {
    g_choosing = false;
    if (w == Current()) return;
    g_before = Current();
    Apply(w);
    Ask("Keep these settings? %d seconds left", Keep, PutBack, kKeepSeconds);
}
void TryChosen() { Try(Chosen()); }
const char* WindowVerb() { return g_choosing ? "Apply" : "Change"; }
void DropChosen() { g_choosing = false; }

app::Monitor MonitorOf(const Window& w) {
    std::vector<app::Monitor> list = app::Monitors();
    auto at = std::find_if(list.begin(), list.end(), [&](const app::Monitor& m) { return m.device == w.monitor; });
    if (at == list.end()) at = std::find_if(list.begin(), list.end(), [](const app::Monitor& m) { return m.primary; });
    return at == list.end() ? list.front() : *at;
}
app::Mode ModeOf(const Window& w) { return w.width && w.height ? app::Mode{w.width, w.height} : MonitorOf(w).desktop; }

const std::vector<app::Mode>& Modes(const std::string& device) {
    static std::map<std::string, std::vector<app::Mode>> cache;
    auto [it, fresh] = cache.try_emplace(device);
    if (!fresh) return it->second;
    auto key = [](const app::Mode& m) { return uint64_t(m.width) << 32 | m.height; };
    std::map<uint64_t, app::Mode> sorted;
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    std::wstring name(device.begin(), device.end());
    for (DWORD i = 0; EnumDisplaySettingsW(name.c_str(), i, &dm); i++) {
        app::Mode m{dm.dmPelsWidth, dm.dmPelsHeight};
        if (dm.dmBitsPerPel >= 32 && m.width >= 640) sorted[key(m)] = m;
    }
    for (auto& [k, m] : sorted) it->second.push_back(m);
    return it->second;
}

std::string ModeName() {
    constexpr const char* kNames[] = {"Fullscreen", "Borderless", "Windowed"};
    return kNames[std::min(uint32_t(Chosen().mode), 2u)];
}
void StepMode(int step) {
    Window w = Chosen();
    w.mode = app::DisplayMode(Wrap(int(w.mode), step, 3));
    Choose(w);
}
std::string ResolutionName() { return Size(ModeOf(Chosen())); }
void StepResolution(int step) {  // stops at the ends
    Window w = Chosen();
    app::Monitor monitor = MonitorOf(w);
    app::Mode now = ModeOf(w), to = now;
    auto less = [](const app::Mode& a, const app::Mode& b) {
        return a.width != b.width ? a.width < b.width : a.height < b.height;
    };
    const std::vector<app::Mode>& modes = Modes(monitor.device);
    if (step > 0) {
        for (const app::Mode& m : modes)
            if (less(now, m)) { to = m; break; }
    } else {
        for (const app::Mode& m : modes)
            if (less(m, now)) to = m;
    }
    bool desktop = to.width == monitor.desktop.width && to.height == monitor.desktop.height;
    w.width = desktop ? 0 : to.width;
    w.height = desktop ? 0 : to.height;
    Choose(w);
}
std::string MonitorName() {
    app::Monitor m = MonitorOf(Chosen());
    return std::to_string(m.number) + (m.primary ? " (primary)" : "");
}
void StepMonitor(int step) {
    std::vector<app::Monitor> list = app::Monitors();
    Window w = Chosen();
    std::string now = MonitorOf(w).device;
    int at = 0;
    for (size_t i = 0; i < list.size(); i++)
        if (list[i].device == now) at = int(i);
    const app::Monitor& m = list[size_t(Wrap(at, step, int(list.size())))];
    w.monitor = m.primary ? "" : m.device;
    w.width = w.height = 0;  // the old size may not exist there
    Choose(w);
}
bool MoreMonitors() {
    static const bool more = app::Monitors().size() > 1;  // asked every frame
    return more;
}
std::string WindowHelp() {
    return g_choosing ? "Not in use yet: choose Apply changes" : "Left and right choose, Apply changes puts it in use";
}
std::string MonitorHelp() { return MoreMonitors() ? WindowHelp() : "Only one monitor is connected"; }

// ---- the rest takes effect and is saved at once

constexpr int kRenderMin = 20, kRenderMax = 200, kRenderStep = 5;  // the F10 panel's

float RenderShare() { return float(int(app::Get().render_percent) - kRenderMin) / float(kRenderMax - kRenderMin); }
void SetRender(int percent) {
    uint32_t p = uint32_t(std::clamp(percent, kRenderMin, kRenderMax));
    if (p == app::Get().render_percent) return;
    app::Get().render_percent = p;
    app::Save();
}
void SetRenderShare(float share) {
    SetRender(kRenderMin + kRenderStep * int(std::lround(share * float((kRenderMax - kRenderMin) / kRenderStep))));
}
void StepRender(int step) { SetRender(int(app::Get().render_percent) + step * kRenderStep); }
std::string RenderHelp() {
    uint32_t p = app::Get().render_percent;
    app::Mode m = ModeOf(Current());
    return std::to_string(p) + "% of the resolution: " + Size({m.width * p / 100, m.height * p / 100});
}

std::string ColourName() {
    constexpr const char* kNames[] = {"Off", "Protanopia", "Deuteranopia", "Tritanopia"};
    return kNames[std::min(app::Get().colour_blind, 3u)];
}
void StepColour(int step) {
    app::Get().colour_blind = uint32_t(Wrap(int(app::Get().colour_blind), step, 4));
    app::Save();
}

constexpr uint32_t kCaps[] = {30, 60, 75, 90, 120, 144, 165, 240, 360, app::kFpsCapRefresh, 0};  // the F10 panel's
int CapIndex() {
    auto at = std::find(std::begin(kCaps), std::end(kCaps), app::Get().fps_cap);
    return at == std::end(kCaps) ? -1 : int(at - std::begin(kCaps));
}
std::string CapName() {
    uint32_t cap = app::Get().fps_cap;
    return cap == app::kFpsCapRefresh ? "Refresh rate (" + std::to_string(app::RefreshCap()) + ")" : cap ? std::to_string(cap) : "Unlimited";
}
void StepCap(int step) {
    int i = CapIndex();
    app::Get().fps_cap = i < 0 ? 60 : kCaps[Wrap(i, step, int(std::size(kCaps)))];
    app::Save();
}

// a preset's own stay with it
void ResetSpeed() {
    app::Settings& s = app::Get();
    s.upscaling = app::Settings{}.upscaling;
    s.frame_generation = false;
    if (s.preset != app::presets::Preset::Custom) return;
    s.render_percent = app::Settings{}.render_percent;
    s.fps_cap = app::Settings{}.fps_cap;
}

void ResetDisplay() {
    const app::Settings defaults{};
    app::Settings& s = app::Get();
    ResetSpeed();
    s.colour_blind = defaults.colour_blind;
    s.vsync = defaults.vsync;
    s.hdr_output = defaults.hdr_output;
    pc::g_ultrawide = 1;
    app::Save();
    LOGR("PC settings: display page restored to its defaults");
    Try({defaults.monitor, defaults.display_mode, defaults.width, defaults.height});
}

constexpr Row kRenderRow{.kind = Kind::Slider, .label = "Render scale", .help = RenderHelp, .step = StepRender,
                         .get = RenderShare, .set = SetRenderShare};
constexpr Row kUpscalingRow{.kind = Kind::Choice, .label = "Upscaling",
                            .help = [] { return std::string(app::Fsr3() ? "Smooths edges too. Quality to Performance are faster, Native is sharper and slower"
                                                            : app::Get().render_percent < 100
                                                                ? "Sharpens the picture drawn at a lower render scale"
                                                                : "Works at a render scale below 100%"); },
                            .step = [](int step) {
                                app::StepUpscaling(step);
                                app::Save();
                            },
                            .value = [] { return std::string(app::kUpscalingNames[size_t(app::UsedUpscaling())]); }};
constexpr Row kGenerateRow{.kind = Kind::Toggle, .label = "Frame generation",
                           .help = [] {
                               return std::string(!(gpu::g_temporal & gpu::kCanGenerate) ? "Needs Direct3D 12"
                                                                                         : "Shows a made up frame between two drawn ones");
                           },
                           .step = [](int) { app::Get().frame_generation = !app::Get().frame_generation; app::Save(); },
                           .on = [] { return app::Get().frame_generation && (gpu::g_temporal & gpu::kCanGenerate); },
                           .enabled = [] { return (gpu::g_temporal & gpu::kCanGenerate) != 0; }};
constexpr Row kCapRow{.kind = Kind::Choice, .label = "Frame rate cap",
                      .help = [] { return std::string("The most frames drawn in a second. 60 is the console's"); },
                      .step = StepCap, .value = CapName};

constexpr Row kUltrawideRow{.kind = Kind::Toggle, .label = "Ultrawide view",
                            .help = [] {
                                const app::Mode m = ModeOf(Current());
                                return std::string(m.width * 9 > m.height * 17 ? "Off: 16:9 with black at the sides"
                                                                               : "For screens wider than 16:9");
                            },
                            .step = [](int) { pc::g_ultrawide = !pc::g_ultrawide; app::Save(); },
                            .on = [] { return pc::g_ultrawide != 0; }};

constexpr Row kDisplayRows[] = {
    {.kind = Kind::Choice, .label = "Display mode", .help = WindowHelp, .step = StepMode, .value = ModeName,
     .confirm = [] { g_choosing ? TryChosen() : StepMode(1); }, .verb = WindowVerb},
    {.kind = Kind::Choice, .label = "Resolution", .help = WindowHelp, .step = StepResolution, .value = ResolutionName,
     .confirm = [] { g_choosing ? TryChosen() : StepResolution(1); }, .verb = WindowVerb},
    {.kind = Kind::Choice, .label = "Monitor", .help = MonitorHelp, .step = StepMonitor, .value = MonitorName,
     .enabled = MoreMonitors, .confirm = [] { g_choosing ? TryChosen() : StepMonitor(1); }, .verb = WindowVerb},
    {.kind = Kind::Action, .label = "Apply changes",
     .help = [] { return std::string(g_choosing ? "Then keep them within 15 seconds, or the old ones return"
                                                : "Display mode, resolution and monitor are as chosen"); },
     .step = [](int) { TryChosen(); }, .enabled = [] { return g_choosing; }},
    kRenderRow,
    kUpscalingRow,
    kGenerateRow,
    {.kind = Kind::Toggle, .label = "V-Sync", .help = [] { return std::string("Shows whole frames only, without tearing"); },
     .step = [](int) { app::Get().vsync = !app::Get().vsync; app::Save(); }, .on = [] { return app::Get().vsync; }},
    kCapRow,
    kUltrawideRow,
    {.kind = Kind::Toggle, .label = "HDR",
     .help = [] { return std::string(gpu::HdrOn() ? "HDR10 output" : "Needs a display with HDR switched on in Windows"); },
     .step = [](int) { app::Get().hdr_output = !app::Get().hdr_output; app::Save(); },
     .on = [] { return app::Get().hdr_output && gpu::HdrOn(); }, .enabled = [] { return gpu::HdrOn(); }},
    {.kind = Kind::Choice, .label = "Color blind", .help = [] { return std::string("Shifts colors that are hard to tell apart"); },
     .step = StepColour, .value = ColourName},
    {.kind = Kind::Action, .label = "Reset to defaults", .help = [] { return std::string("This page only"); },
     .step = [](int) { Ask("Reset the display settings?", ResetDisplay, nullptr); }},
};
constexpr Page kDisplay{"Display", kDisplayRows, DropChosen};

// ---- Graphics

std::string Times(uint32_t n) { return n ? std::to_string(n) + "x" : "Off"; }
void StepPanel(const char* row, int step) { app::panel::StepSettingsRow(row, step); }  // the F10 panel's own steps
void Flip(bool& flag) {
    flag = !flag;
    app::Save();
}

void ResetGraphics() {
    const app::Settings defaults{};
    app::Settings& s = app::Get();
    s.renderer = defaults.renderer;
    s.ray_tracing = defaults.ray_tracing;
    s.ray_shadows = defaults.ray_shadows;
    s.ray_bounce = defaults.ray_bounce;
    s.ray_glow = defaults.ray_glow;
    s.custom_textures = defaults.custom_textures;
    s.hd_movies = defaults.hd_movies;
    pc::g_movie_bars = false;
    s.dump_textures = defaults.dump_textures;
    s.texture_dump_format = defaults.texture_dump_format;
    app::ApplyPreset(defaults.preset);  // antialiasing, filtering, render scale, frame rate cap and HD
    app::Save();
    LOGR("PC settings: graphics page restored to its defaults");
}

std::string AaName() {
    int i = app::AaIndex();
    return i < 0 ? "Custom" : app::presets::AaChoices()[size_t(i)].name;
}
std::string AaHelp() {
    int i = app::AaIndex();
    return i < 0 ? "A mix from the settings file, left as it is" : app::presets::AaChoices()[size_t(i)].help;
}
std::string PresetHelp() {
    using app::presets::Preset;
    Preset p = app::Get().preset;
    if (p != Preset::Automatic) return app::presets::Help(p);
    return std::string("Picked for this PC and its monitor: ") + app::presets::Name(app::AutomaticPreset());
}

// a ray tracing setting's row, off and dimmed where the card can't do it
template <app::RayTracing app::Settings::*kSetting>
constexpr Row RayRow(const char* label, std::string (*help)()) {
    return {.kind = Kind::Choice, .label = label, .help = help,
            .step = [](int step) {
                app::Get().*kSetting = app::RayTracing(Wrap(int(app::Get().*kSetting), step, kSetting == &app::Settings::ray_bounce ? 4 : 3));
                app::RefreshPreset();  // Automatic and Ultra aim at a rate that holds with it
                app::Save();
            },
            .value = [] {
                constexpr const char* kNames[] = {"Off", "Low", "High", "Path traced"};  // by app::RayTracing
                return std::string(kNames[gpu::g_can_ray_trace ? uint32_t(app::Get().*kSetting) : 0]);
            },
            .enabled = [] { return gpu::g_can_ray_trace.load(); }};
}
std::string RayHelp(const char* help) {
    return gpu::g_can_ray_trace ? help : "Needs Direct3D 12 and a graphics card with DXR 1.1";
}

constexpr Row kGraphicsRows[] = {
    {.kind = Kind::Choice, .label = "Graphics preset", .help = PresetHelp,
     .step = [](int step) { StepPanel("GRAPHICS PRESET", step); },
     .value = [] { return std::string(app::presets::Name(app::Get().preset)); }},
    {.kind = Kind::Choice, .label = "Renderer",
     .help = [] { return std::string(app::panel::RendererChoice() ? "Changes while the game runs"
                                                                  : "The launcher installs others"); },
     .step = [](int step) { StepPanel("RENDERER", step); },
     .value = [] { return std::string(app::RendererName(app::Get().renderer)); },
     .enabled = app::panel::RendererChoice},
    {.kind = Kind::Choice, .label = "Anti-aliasing", .help = AaHelp,
     .step = [](int step) { app::StepAa(step); app::Save(); }, .value = AaName},
    RayRow<&app::Settings::ray_tracing>("Ray tracing", [] { return RayHelp("Soft shade where objects meet. Costs speed"); }),
    // short, so that the names end before the values
    RayRow<&app::Settings::ray_shadows>(
        "RT shadows", [] { return RayHelp("Shadows of characters, sharp where they touch the ground"); }),
    RayRow<&app::Settings::ray_bounce>(
        "RT bounce light", [] { return RayHelp("Surfaces light each other. Path traced follows light further, for the fastest cards"); }),
    RayRow<&app::Settings::ray_glow>(
        "RT effect light", [] { return RayHelp("Beams, shots and sparks light what is around them"); }),
    {.kind = Kind::Choice, .label = "Texture filtering",
     .help = [] { return std::string("Anisotropic: sharper textures seen at an angle"); },
     .step = [](int step) { StepPanel("ANISOTROPIC FILTERING", step); },
     .value = [] { return Times(app::Get().aniso); }},
    {.kind = Kind::Toggle, .label = "Replacement textures",
     .help = [] { return std::string("Uses the images in textures\\replacement"); },
     .step = [](int) { Flip(app::Get().custom_textures); }, .on = [] { return app::Get().custom_textures; }},
    {.kind = Kind::Toggle, .label = "HD movies",
     .help = [] { return std::string(gpu::movies::HaveFiles() ? "Uses the HD movies the launcher installed"
                                                              : "Install HD movies in the launcher first"); },
     .step = [](int) { Flip(app::Get().hd_movies); },
     .on = [] { return app::Get().hd_movies && gpu::movies::HaveFiles(); }, .enabled = gpu::movies::HaveFiles},
    {.kind = Kind::Toggle, .label = "Movie black bars",
     .help = [] { return std::string("Off: movies and story scenes fill a wide screen"); },
     .step = [](int) { pc::g_movie_bars = !pc::g_movie_bars; app::Save(); },
     .on = [] { return pc::g_movie_bars.load(); }},
    {.kind = Kind::Header, .label = "Texture dumping"},
    {.kind = Kind::Toggle, .label = "Dump textures",
     .help = [] { return std::string("Writes the game's textures into textures\\dumps"); },
     .step = [](int) { Flip(app::Get().dump_textures); }, .on = [] { return app::Get().dump_textures; }},
    {.kind = Kind::Choice, .label = "Dump format",
     .help = [] { return std::string(app::Get().dump_textures ? "DDS keeps the console's compression"
                                                              : "Turn Dump textures on first"); },
     .step = [](int step) { StepPanel("DUMP FORMAT", step); },
     .value = [] { return std::string(app::Get().texture_dump_format ? "DDS" : "PNG"); },
     .enabled = [] { return app::Get().dump_textures; }},
    {.kind = Kind::Action, .label = "Reset to defaults", .help = [] { return std::string("This page only"); },
     .step = [](int) { Ask("Reset the graphics settings?", ResetGraphics, nullptr); }},
};
constexpr Page kGraphics{"Graphics", kGraphicsRows};

// ---- Performance

void ResetPerformance() {
    const app::Settings defaults{};
    app::Settings& s = app::Get();
    s.async_shaders = defaults.async_shaders;
    ResetSpeed();
    pc::g_frame_rate = false;
    app::Save();
    LOGR("PC settings: performance page restored to its defaults");
}

constexpr Row kPerformanceRows[] = {
    {.kind = Kind::Toggle, .label = "Background shaders",
     .help = [] { return std::string("Less stutter; new objects can appear a moment late"); },
     .step = [](int) { Flip(app::Get().async_shaders); }, .on = [] { return app::Get().async_shaders; }},
    {.kind = Kind::Toggle, .label = "Show frame rate",
     .help = [] { return std::string("A counter in the top right corner"); },
     .step = [](int) { pc::g_frame_rate = !pc::g_frame_rate; app::Save(); },
     .on = [] { return pc::g_frame_rate.load(); }},
    kRenderRow,
    kUpscalingRow,
    kGenerateRow,
    kCapRow,
    {.kind = Kind::Action, .label = "Reset to defaults", .help = [] { return std::string("This page only"); },
     .step = [](int) { Ask("Reset the performance settings?", ResetPerformance, nullptr); }},
};
constexpr Page kPerformance{"Performance", kPerformanceRows};

// ---- a slider over one of the port's own numbers, in steps

const pc::Number& NumberOf(const std::atomic<uint32_t>& value) {
    for (const pc::Number& n : pc::kNumbers)
        if (&n.value == &value) return n;
    return pc::kNumbers[0];
}
float ShareOf(const std::atomic<uint32_t>& value) {
    const pc::Number& n = NumberOf(value);
    return float(int(value.load()) - int(n.lowest)) / float(n.highest - n.lowest);
}
void SetNumber(std::atomic<uint32_t>& value, int to) {
    const pc::Number& n = NumberOf(value);
    uint32_t v = uint32_t(std::clamp(to, int(n.lowest), int(n.highest)));
    if (v == value) return;
    value = v;
    pc::ApplyVolume();
    app::Save();
}
void SetShare(std::atomic<uint32_t>& value, float share, int step) {
    const pc::Number& n = NumberOf(value);
    SetNumber(value, int(n.lowest) + step * int(std::lround(share * float(n.highest - n.lowest) / float(step))));
}
std::string Percent(const std::atomic<uint32_t>& value) { return std::to_string(value.load()) + "%"; }

template <std::atomic<uint32_t>& Value, int Step>
constexpr Row Slider(const char* label, std::string (*help)(), bool (*enabled)() = nullptr) {
    return {.kind = Kind::Slider, .label = label, .help = help,
            .step = [](int step) { SetNumber(Value, int(Value.load()) + step * Step); },
            .get = [] { return ShareOf(Value); }, .set = [](float share) { SetShare(Value, share, Step); },
            .enabled = enabled};
}

// ---- Audio

std::string OutputName() {
    constexpr const char* kNames[] = {"Auto", "Stereo", "Surround", "Mono"};  // audio::kOutput...
    return kNames[std::min(app::Get().audio_output, 3u)];
}
void SetOutput(uint32_t mode) {
    app::Get().audio_output = mode;
    audio::SetOutputMode(mode);
    app::Save();
}

void ResetAudio() {
    pc::g_volume = 100;
    pc::g_mute_background = false;
    pc::ApplyVolume();
    SetOutput(app::Settings{}.audio_output);
    LOGR("PC settings: audio page restored to its defaults");
}

constexpr Row kAudioRows[] = {
    {.kind = Kind::Choice, .label = "Output",
     .help = [] { return std::string("Auto follows the speakers set up in Windows"); },
     .step = [](int step) { SetOutput(uint32_t(Wrap(int(app::Get().audio_output), step, 4))); }, .value = OutputName},
    Slider<pc::g_volume, 5>("Master volume", [] {
        return Percent(pc::g_volume) + ". Effects, music and voice are in Options";
    }),
    {.kind = Kind::Toggle, .label = "Mute in background",
     .help = [] { return std::string(app::Get().pause_on_focus_loss
                                         ? "Only when Pause in background is off (System)"
                                         : "Silent while another window is in front"); },
     .step = [](int) { pc::g_mute_background = !pc::g_mute_background; app::Save(); },
     .on = [] { return pc::g_mute_background.load(); }, .enabled = [] { return !app::Get().pause_on_focus_loss; }},
    {.kind = Kind::Action, .label = "Reset to defaults", .help = [] { return std::string("This page only"); },
     .step = [](int) { Ask("Reset the audio settings?", ResetAudio, nullptr); }},
};
constexpr Page kAudio{"Audio", kAudioRows};

// ---- Controls

void ResetControls() {
    for (std::atomic<uint32_t>* v : {&pc::g_vibration, &pc::g_dead_left, &pc::g_dead_right, &pc::g_camera_speed,
                                     &pc::g_mouse_speed, &pc::g_modern_controls, &pc::g_modern_camera,
                                     &pc::g_camera_speed_y, &pc::g_camera_distance, &pc::g_field_of_view,
                                     &pc::g_dilation_speed})
        *v = NumberOf(*v).fallback;
    pc::g_invert_x = pc::g_invert_y = pc::g_swap_sticks = pc::g_mouse_camera = false;
    pc::g_button_pictures = 0;
    app::Save();
    LOGR("PC settings: controls page restored to its defaults");
}

void FlipOwn(std::atomic<bool>& flag) {
    flag = !flag;
    app::Save();
}

std::string ButtonSet() {
    constexpr const char* kNames[] = {"Automatic", "Xbox", "PlayStation"};
    return kNames[std::min<uint32_t>(pc::g_button_pictures, 2)];
}

template <std::atomic<uint32_t>& Value>
void StepNumber(int by) {
    Value = uint32_t(app::panel::Wrap(int(Value.load()), by, int(NumberOf(Value).highest) + 1));
    app::Save();
}
bool ModernCamera() { return pc::g_modern_camera != 0; }
std::string Style(uint32_t modern) { return modern ? "Modern" : "Original"; }

constexpr Row kControlRows[] = {
    {.kind = Kind::Choice, .label = "Control scheme",
     .help = [] {
         return std::string(pc::g_modern_controls ? "LB and RB morph, RT attacks, LT blocks, in every form"
                                                  : "As on the first Xbox: X fires, the triggers morph");
     },
     .step = StepNumber<pc::g_modern_controls>, .value = [] { return Style(pc::g_modern_controls); }},
    {.kind = Kind::Choice, .label = "Camera",
     .help = [] {
         return std::string(ModernCamera() ? "Turns freely. The D-pad puts it behind you" : "As on the first Xbox");
     },
     .step = StepNumber<pc::g_modern_camera>, .value = [] { return Style(pc::g_modern_camera); }},
    {.kind = Kind::Choice, .label = "Camera distance",
     .help = [] { return std::string(ModernCamera() ? "How far behind you it stays" : "For the Modern camera"); },
     .step = StepNumber<pc::g_camera_distance>,
     .value = [] {
         constexpr const char* kNames[] = {"Near", "Normal", "Far"};
         return std::string(kNames[std::min<uint32_t>(pc::g_camera_distance, 2)]);
     },
     .enabled = ModernCamera},
    Slider<pc::g_field_of_view, 5>("Field of view", [] {
        return ModernCamera() ? std::to_string(pc::g_field_of_view.load()) + ". The game's own is 85"
                              : std::string("For the Modern camera");
    }, ModernCamera),
    Slider<pc::g_dilation_speed, 5>("Time Dilation speed", [] {
        return pc::g_dilation_speed == 100 ? std::string("100% is the original speed")
                                           : Percent(pc::g_dilation_speed) + ". 100% is the original speed, lower gives more time";
    }),
    Slider<pc::g_vibration, 10>("Vibration strength", [] {
        return Percent(pc::g_vibration) + ". The game's own On and Off is in Options";
    }),
    {.kind = Kind::Action, .label = "Test vibration",
     .help = [] {
         if (!input::AnyController()) return std::string("No controller is connected");
         if (!pc::g_vibration) return std::string("The strength is 0%: nothing moves");
         return "Both motors for a second at " + Percent(pc::g_vibration);
     },
     .step = [](int) { input::TestRumble(uint16_t(0xFFFF * pc::g_vibration / 100), 1000); },
     .enabled = [] { return input::AnyController(); }},
    Slider<pc::g_dead_left, 5>("Left dead zone", [] {
        return Percent(pc::g_dead_left) + " of the left stick's travel is ignored";
    }),
    Slider<pc::g_dead_right, 5>("Right dead zone", [] {
        return Percent(pc::g_dead_right) + " of the right stick's travel is ignored";
    }),
    Slider<pc::g_camera_speed, 5>("Camera sensitivity", [] {
        return Percent(pc::g_camera_speed) + (pc::g_camera_speed > 100 ? ": top speed with less stick travel"
                                                                       : " of the usual turn speed");
    }),
    Slider<pc::g_camera_speed_y, 5>("Vertical sensitivity", [] {
        return ModernCamera() ? Percent(pc::g_camera_speed_y) + " of the usual speed up and down"
                              : std::string("For the Modern camera");
    }, ModernCamera),
    {.kind = Kind::Choice, .label = "Button pictures",
     .help = [] {
         if (pc::g_button_pictures) return std::string("Always these, whatever controller is connected");
         return std::string("Those of the controller in use, now ") + (keyboard::PlayStation() ? "PlayStation" : "Xbox");
     },
     .step = [](int by) {
         pc::g_button_pictures = uint32_t(app::panel::Wrap(int(pc::g_button_pictures.load()), by, 3));
         app::Save();
     },
     .value = ButtonSet},
    {.kind = Kind::Toggle, .label = "Invert camera X",
     .help = [] { return std::string("Turns the camera the other way left and right"); },
     .step = [](int) { FlipOwn(pc::g_invert_x); }, .on = [] { return pc::g_invert_x.load(); }},
    {.kind = Kind::Toggle, .label = "Invert camera Y",
     .help = [] { return std::string("Turns the camera the other way up and down. So does Pitch Axis"); },
     .step = [](int) { FlipOwn(pc::g_invert_y); }, .on = [] { return pc::g_invert_y.load(); }},
    {.kind = Kind::Toggle, .label = "Swap sticks",
     .help = [] { return std::string("Move with the right stick, look with the left, in levels"); },
     .step = [](int) { FlipOwn(pc::g_swap_sticks); }, .on = [] { return pc::g_swap_sticks.load(); }},
    {.kind = Kind::Toggle, .label = "Mouse camera",
     .help = [] { return std::string("The mouse turns the camera while you play"); },
     .step = [](int) { FlipOwn(pc::g_mouse_camera); }, .on = [] { return pc::g_mouse_camera.load(); }},
    Slider<pc::g_mouse_speed, 25>(
        "Mouse sensitivity", [] { return Percent(pc::g_mouse_speed); }, [] { return pc::g_mouse_camera.load(); }),
    {.kind = Kind::Action, .label = "Reset to defaults", .help = [] { return std::string("This page only"); },
     .step = [](int) { Ask("Reset the control settings?", ResetControls, nullptr); }},
};
constexpr Page kControlsPage{"Controls", kControlRows, input::StopTestRumble};

// ---- Buttons and keys

void ResetBindings() {
    keyboard::ResetKeys();
    keyboard::ResetPad();
    app::Save();
    LOGR("PC settings: buttons and keys restored to their defaults");
}

constexpr size_t kBindCount = keyboard::kCount + keyboard::kPadControls + 3;
std::array<Row, kBindCount> BindRows() {
    std::array<Row, kBindCount> rows{};
    size_t n = 0;
    rows[n++] = {.kind = Kind::Header, .label = "Keyboard and mouse"};
    for (int c = 0; c < keyboard::kCount; c++)
        rows[n++] = {.kind = Kind::Bind, .label = keyboard::kControls[c].label, .control = c};
    rows[n++] = {.kind = Kind::Header, .label = "Controller"};
    for (int c = 0; c < keyboard::kPadControls; c++)
        rows[n++] = {.kind = Kind::Bind, .label = keyboard::kControls[c].label, .control = c, .pad = true};
    rows[n++] = {.kind = Kind::Action, .label = "Reset to defaults",
                 .help = [] { return std::string("Every key and button on this page"); },
                 .step = [](int) { Ask("Reset all keys and buttons?", ResetBindings, nullptr); }};
    return rows;
}
const std::array<Row, kBindCount> kBindRows = BindRows();
const Page kButtons{"Buttons and keys", kBindRows};

// ---- System

std::filesystem::path CrashUpload() { return app::ExeDir() / "crash_upload.json"; }
bool Uploading() {
    std::error_code ec;
    return std::filesystem::exists(CrashUpload(), ec);
}
void StopUploading() {
    std::error_code ec;
    std::filesystem::remove(CrashUpload(), ec);
    LOGR("PC settings: automatic crash report upload %s", ec ? "could not be turned off" : "turned off");
}

void OpenLogs() {
    std::filesystem::path dir = app::ExeDir() / "logs";
    LOGR("PC settings: opening the logs folder");
    // a test run opens nothing on the screen of whoever is using the PC
    if (std::getenv("ALTERECHO_OFFSCREEN")) return;
    ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
bool NotFullscreen() { return app::Get().display_mode != app::DisplayMode::Fullscreen; }

void ResetSystem() {
    app::Get().pause_on_focus_loss = app::Settings{}.pause_on_focus_loss;
    app::Save();
    LOGR("PC settings: system page restored to its defaults");
}
void ResetAll() {
    g_choosing = false;
    RestoreEverything();
    app::ApplyDisplay();
    LOGR("PC settings: everything restored to its defaults");
}

constexpr Row kSystemRows[] = {
    {.kind = Kind::Header, .label = "Alter Echo PC port, built " __DATE__},
    {.kind = Kind::Toggle, .label = "Pause in background",
     .help = [] { return std::string("Stops the game while another window is in front"); },
     .step = [](int) { Flip(app::Get().pause_on_focus_loss); },
     .on = [] { return app::Get().pause_on_focus_loss; }},
    {.kind = Kind::Toggle, .label = "Crash reports",
     .help = [] { return std::string(Uploading() ? "Uploaded automatically. Turn off here"
                                                 : "Not uploaded. The launcher sets that up"); },
     .step = [](int) { Ask("Stop uploading crash reports?", StopUploading, nullptr); }, .on = Uploading,
     .enabled = Uploading},
    {.kind = Kind::Action, .label = "Open logs folder",
     .help = [] { return std::string(NotFullscreen() ? "In Windows Explorer" : "Not in fullscreen"); },
     .step = [](int) { OpenLogs(); }, .enabled = NotFullscreen},
    {.kind = Kind::Action, .label = "Reset all PC settings",
     .help = [] { return std::string("Every page, keys and buttons too"); },
     .step = [](int) { Ask("Reset all PC settings?", ResetAll, nullptr); }},
    {.kind = Kind::Action, .label = "Reset to defaults", .help = [] { return std::string("This page only"); },
     .step = [](int) { Ask("Reset the system settings?", ResetSystem, nullptr); }},
};
constexpr Page kSystem{"System", kSystemRows};

// ---- the categories

constexpr Row Category(const char* label, std::string (*help)(), void (*open)(int)) {
    return {.kind = Kind::Action, .label = label, .help = help, .step = open};
}
constexpr Row kMainRows[] = {
    Category("Display", [] { return std::string("Window, resolution, V-Sync and colors"); },
             [](int) { Open(kDisplay); }),
    Category("Graphics", [] { return std::string("Preset, renderer, anti-aliasing and textures"); },
             [](int) { Open(kGraphics); }),
    Category("Performance", [] { return std::string("Shaders, frame rate and render scale"); },
             [](int) { Open(kPerformance); }),
    Category("Audio", [] { return std::string("Speakers and volume"); }, [](int) { Open(kAudio); }),
    Category("Controls", [] { return std::string("Vibration, sticks and camera"); },
             [](int) { Open(kControlsPage); }),
    Category("Buttons and keys", [] { return std::string("Which key or button does what"); },
             [](int) { Open(kButtons); }),
    Category("System", [] { return std::string("Background, crash reports and resets"); },
             [](int) { Open(kSystem); }),
};

}  // namespace

constinit const Page kMain{"PC Settings", kMainRows};

void RestoreEverything() {
    {
        std::lock_guard lock(app::UiLock());  // the window thread reads the monitor's name
        app::Get() = app::Settings{};
    }
    audio::SetOutputMode(app::Get().audio_output);
    pc::ResetOptions();
    app::ApplyPreset(app::Get().preset);
    app::Save();
}

}  // namespace pcmenu
