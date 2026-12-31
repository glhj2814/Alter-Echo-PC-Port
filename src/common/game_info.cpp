#include <algorithm>
#include <cstdlib>
#include <iterator>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <imgui.h>
#include <toml++/toml.hpp>

#include "app/app.h"
#include "app/panel.h"
#include "audio/audio.h"
#include "core/input.h"
#include "core/log.h"
#include "gpu/backend.h"
#include "kernel/kernel.h"

#include "crash_logger.h"
#include "keyboard.h"
#include "options.h"
#include "game/movie_export.h"
#include "game/pc_menu.h"
#include "game/scripts.h"
#include "game/skip.h"

namespace pc {

void ApplyVolume() {
    float v = float(g_volume) / 100.0f;
    audio::SetVolume(v * v);  // the ear hears loudness on a curve
}

void ResetOptions() {
    for (const Number& n : kNumbers) n.value = n.fallback;
    for (const Flag& f : kFlags) f.value = false;
    keyboard::ResetKeys();
    keyboard::ResetPad();
    ApplyVolume();
}

}  // namespace pc

namespace {
// the launcher's: the title menu's fire, with the purple of its sliders on what can be changed
constexpr app::panel::Colors kColors = {
    .background = {0.110f, 0.035f, 0.020f, 0.94f},
    .border = {0.560f, 0.360f, 0.740f, 0.90f},
    .line = {0.560f, 0.360f, 0.740f, 0.45f},
    .text = {1.0f, 0.965f, 0.925f, 1.0f},
    .heading = {1.0f, 0.660f, 0.200f, 1.0f},
    .selected = {0.380f, 0.225f, 0.560f, 1.0f},
    .tab = {0.170f, 0.090f, 0.200f, 1.0f},
    .tab_hovered = {0.380f, 0.225f, 0.560f, 1.0f},
    .button = {0.265f, 0.150f, 0.400f, 1.0f},
    .button_hovered = {0.380f, 0.225f, 0.560f, 1.0f},
};

void Init() {
    app::panel::SetColors(kColors);
    movieexport::RunIfAsked();
    crashlog::Install(app::ExeDir(), logx::Path());
    crashlog::PushPending(app::ExeDir());
    pcmenu::Start();
}

// a value of the wrong kind or out of range: the default, or the nearest end
void LoadOwn(const void* table) {
    const toml::table& t = *static_cast<const toml::table*>(table);
    for (const pc::Number& n : pc::kNumbers) {
        int64_t v = t[n.key].value<int64_t>().value_or(n.fallback);
        n.value = uint32_t(std::clamp<int64_t>(v, n.lowest, n.highest));
    }
    for (const pc::Flag& f : pc::kFlags) f.value = t[f.key].value<bool>().value_or(false);
    keyboard::Load(table);
    pc::ApplyVolume();
}

void SaveOwn(void* table) {
    toml::table& t = *static_cast<toml::table*>(table);
    for (const pc::Number& n : pc::kNumbers) t.insert_or_assign(n.key, int64_t(n.value.load()));
    for (const pc::Flag& f : pc::kFlags) t.insert_or_assign(f.key, f.value.load());
    keyboard::Save(table);
}

// the settings panel first: open, it takes the pad for itself
void PollPad(int port, input::Pad& pad) {
    if (port == 0 && (pad.buttons || std::any_of(std::begin(pad.analog), std::end(pad.analog), [](uint8_t v) { return v > 64; }) ||
                      std::abs(int(pad.lx)) > 20000 || std::abs(int(pad.ly)) > 20000))
        pcmenu::Used(pcmenu::Device::Pad);
    if (keyboard::Poll(port, pad) && !app::panel::IsOpen()) pcmenu::Used(pcmenu::Device::Keys);
    app::panel::Pad(port, pad);
}

// the player's strength on top of the game's own On and Off; nothing while the F10 panel is open
void Rumble(int port, uint16_t& left, uint16_t& right) {
    uint32_t strength = pc::g_vibration;
    bool panel = app::panel::IsOpen() || skip::Silent();
    uint16_t was_left = left, was_right = right;
    left = panel ? 0 : uint16_t(left * strength / 100);
    right = panel ? 0 : uint16_t(right * strength / 100);
    static const bool log = std::getenv("ALTERECHO_LOG_INPUT") != nullptr;
    static uint64_t last[4];
    uint64_t now = uint64_t(was_left) << 48 | uint64_t(was_right) << 32 | uint64_t(left) << 16 | right;
    if (log && port >= 0 && port < 4 && now != last[port]) {  // the game sets them every frame
        last[port] = now;
        LOGR("rumble %u %u at %u%%%s gives %u %u, state %u", was_left, was_right, strength, panel ? ", panel open" : "",
             left, right, kernel::R32(0x1E7BF0));
    }
}

// the F10 panel, and the frame rate counter in the top right corner
void Ui(double fps) {
    app::panel::Draw(fps);
    // with the pause off, the game may be silenced instead
    audio::SetMuted(skip::Silent() || (pc::g_mute_background && !app::Get().pause_on_focus_loss &&
                                       GetForegroundWindow() != static_cast<HWND>(app::Window())));
    if (!pc::g_frame_rate) return;
    ImGuiIO& io = ImGui::GetIO();
    float size = std::max(16.0f, io.DisplaySize.y / 40);
    char text[48];
    // with frame generation as many again are shown between the drawn ones
    if (gpu::g_generating) snprintf(text, sizeof(text), "%.0f fps (%.0f drawn)", fps * 2, fps);
    else snprintf(text, sizeof(text), "%.0f fps", fps);
    ImVec2 extent = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, text);
    ImVec2 at(io.DisplaySize.x - extent.x - size * 0.5f, size * 0.25f);
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    draw->AddText(ImGui::GetFont(), size, ImVec2(at.x + 2, at.y + 2), IM_COL32(0, 0, 0, 255), text);
    draw->AddText(ImGui::GetFont(), size, at, IM_COL32(255, 255, 255, 255), text);
}
}  // namespace

// what the runtime asks of the game; strings must be set, hooks may stay null
const app::GameInfo app::kGame = {
    .title = L"Alter Echo",               // window and splash
    .short_title = L"Alter Echo",               // message boxes
    .name = L"AlterEcho",                      // window classes, crash dumps, handover event
    .log = "alterecho",                        // log file prefix
    .settings = "settings.toml",          // settings file beside the exe
    .splash = L"splash",                  // optional splash.png or splash.bmp beside the exe
    .missing = L"Put the game in the assets folder: its disc image (.iso), or default.xbe with its folders beside it.",
    .images = {{"default.xbe", "AlterEcho"}},  // each recompiled xbe and its exe, for title launches
    .options = {},                        // game settings kept in the settings file
    .load = LoadOwn,                         // reads more from the settings file's toml::table
    .save = SaveOwn,                         // writes more into it
    .init = Init,                         // after the settings load, before the window and boot
    .loaded = scripts::Reserve,                    // image in memory, before its entry point runs
    .window = keyboard::Window,           // the game window is up
    .message = pcmenu::Message,           // window messages first, the F10 panel's inside; true takes one
    .ui = Ui,                             // ImGui drawing each frame, the settings panel on F10
    .pad = PollPad,                        // changes a polled pad
    .rumble = Rumble,                     // changes a rumble before it is set
    .frame_aspect = pc::FrameAspect,      // wider than 16:9 on such a screen
    .launcher = L"AlterEchoLauncher.exe",  // installs the renderers
};
