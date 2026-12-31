// Skipping the story scenes (docs/architecture_map.md, "Story scenes"). A skipped scene is not cut: it runs on to its end
// at many times the speed, silent and behind a black picture. Its shots, cameras, timers and messages then come to the
// level's script in the order they always do, so doors, objectives, characters and the next level are as after watching.
#include "game/skip.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstring>
#include <string>

#include "app/panel.h"
#include "audio/audio.h"
#include "common/keyboard.h"
#include "core/log.h"
#include "game/button_pictures.h"
#include "game/pc_menu.h"
#include "gpu/backend.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

using kernel::R32;
using kernel::W32;

namespace {

constexpr uint32_t kState = 0x1E7BF0, kInLevel = 0x19, kStates = 0x1E7BD0, kRenderer = 0x265360;
constexpr uint32_t kFilmInLevel = 0x25, kFilmBefore = 0x21, kExtras = 0x24;  // states that play a film, and the menu's
constexpr uint32_t kHintFont = 0x46BD58, kTextDrawer = 0x46A858;
// the player of conversations
constexpr uint32_t kTalk = 0x547DB8, kTalkOn = kTalk + 0x58, kTalkScene = kTalk + 0x68, kTalkShot = kTalk + 0x6C,
                   kTalkTime = kTalk + 0x70, kSeen = 0xA6;
constexpr uint32_t kBars = 0x1E4A7C;       // 0 off, 1 coming, 2 on, 3 going
constexpr uint32_t kLocked = 0x42C2B4;     // the player does not answer
constexpr uint32_t kDilation = 0x5416B0 + 0x9C, kNoDilation = 5;  // the Time Dilation screen's state
constexpr uint32_t kCamera = 0x427128 + 0x4D84, kCameraPlays = 3;  // the level's scripted cameras

uint8_t& R8(uint32_t va) { return *static_cast<uint8_t*>(kernel::HostPtr(va)); }
uint32_t F(float v) { return std::bit_cast<uint32_t>(v); }
double Now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
uint32_t CallThis(X86Context& ctx, uint32_t self, uint32_t fn, std::initializer_list<uint32_t> args = {}) {
    uint32_t ecx = ctx.ecx;
    ctx.ecx = self;
    uint32_t r = kernel::CallGuest(ctx, fn, args);
    ctx.ecx = ecx;
    return r;
}

// ---- the button

constexpr double kShown = 3, kFade = 0.4, kHold = 0.5;
constexpr int kKeys = 256, kButtons = keyboard::kPadControls;  // the inputs: keys and mouse buttons, then the controller's

uint32_t g_frame = 0;  // of the game, whatever it is doing

struct Prompt {
    bool was[kKeys + kButtons] = {}, stale[kKeys + kButtons] = {};  // stale: down since before the scene
    int input = -1;                                                 // the one that shows
    uint32_t frame = 0;                                             // the last with something to skip
    double seen = 0, until = 0, held = 0;

    static bool Down(int i) { return i < kKeys ? keyboard::KeyDown(i) : keyboard::PadDown(i - kKeys); }

    void Begin() {
        for (int i = 0; i < kKeys + kButtons; i++) stale[i] = was[i] = Down(i);
        input = -1;
        until = held = 0;
    }
    // once a frame while there is something to skip: true once a button has been held for long enough
    bool Update() {
        double now = Now(), passed = std::min(now - seen, 0.1);  // a hitch is no long press
        bool away = !seen || g_frame - frame > 1 || app::panel::IsOpen();
        seen = now;
        frame = g_frame;
        if (away) {  // a new scene, or back from the pause menu
            Begin();
            return false;
        }
        bool fresh = false;
        for (int i = 0; i < kKeys + kButtons; i++) {
            bool down = Down(i);
            if (!down) stale[i] = false;
            if (down && !was[i] && !fresh) {
                fresh = true;
                input = i;
                held = 0;
            }
            was[i] = down;
        }
        if (input < 0) return false;
        if (was[input] && !stale[input]) {
            until = now + kShown;
            if (!fresh) held += passed;
            return held >= kHold;
        }
        held = 0;
        return false;
    }
    void Draw(X86Context& ctx) const;
};
Prompt g_prompt;

// in the corner, over the upper bar where there is one
void Prompt::Draw(X86Context& ctx) const {
    double left = until - Now();
    if (input < 0 || left <= 0) return;
    bool pad = input >= kKeys;
    int which = pad ? input - kKeys : input;
    std::wstring text = L"Skip  ";
    if (buttons::Ready()) text += pad ? buttons::PadChar(which) : buttons::KeyChar(which);
    else text += L"[" + (pad ? keyboard::PadName(which) : keyboard::NameOfKey(which)) + L"]";
    constexpr float kX = 0.88f, kY = 0.075f, kWide = 0.07f;
    float alpha = float(std::min(left / kFade, 1.0));

    constexpr uint32_t kText = 0x880;  // the size of the game's text object
    uint32_t esp = ctx.esp;
    ctx.esp = (ctx.esp - (kText + 16 + 128)) & ~15u;
    uint32_t t = ctx.esp, colour = t + kText, chars = colour + 16;
    const float white[4] = {1, 1, 1, alpha};
    std::memcpy(kernel::HostPtr(colour), white, sizeof(white));
    std::memcpy(kernel::HostPtr(chars), text.c_str(), (text.size() + 1) * 2);
    CallThis(ctx, t, 0xE47E0);
    CallThis(ctx, t, 0xE3430, {R32(kHintFont)});
    CallThis(ctx, t, 0xE35F0, {1, 1});  // centred on the point
    CallThis(ctx, t, 0xE35A0, {1});
    CallThis(ctx, t, 0xE3470, {F(kX), F(kY)});
    CallThis(ctx, t, 0xE5030, {F(1.15f)});
    CallThis(ctx, t, 0xE4E90, {colour, colour, colour, colour});
    pcmenu::g_own_text = true;
    CallThis(ctx, t, 0xE30B0, {chars});
    pcmenu::g_own_text = false;
    CallThis(ctx, kTextDrawer, 0xE5F20, {t});
    ctx.esp = esp;

    // how long it has been held
    float part = float(std::min(held / kHold, 1.0));
    if (part <= 0) return;
    uint32_t r = R32(kRenderer);
    CallThis(ctx, r, R32(R32(r) + 0x12C), {0xFFFFFFFFu, F(kX - kWide / 2), F(kY + 0.034f), F(kX - kWide / 2 + kWide * part),
                                          F(kY + 0.04f), F(1), F(1), F(1), F(alpha), F(1), 0, 0, 0, 0, 0});
}

// ---- running on

constexpr float kStep = 1.0f / 30;         // the longest frame the original was made for
constexpr double kLongest = 20;            // seconds of the player's time, then the rest is shown
constexpr double kBetween = 0.25;          // seconds of the game after which a scene is over
constexpr double kQuiet = 0.3;             // what the sound still has in its buffers

// Two black frames are drawn before pictures stop, and one frame is drawn unseen at the end: the renderer works a frame
// behind, and must have shown the black one by then and be past the last without a picture.
enum class Run { Off, Black, Black2, Fast, Last } g_run = Run::Off;
double g_began = 0, g_game = 0, g_free = 0;  // when, and seconds of the game: since, without a scene
uint32_t g_frames = 0;
std::atomic<double> g_quiet_until{0};

bool Talking() { return R8(kTalkOn) != 0; }
bool CameraPlays() { return R32(kCamera) == kCameraPlays; }
// its grid and its attacks are play, also when a script starts them: never run fast
bool Dilating() { return R32(kDilation) != kNoDilation; }
// the player can only watch
bool SceneOn() {
    uint32_t bars = R32(kBars);
    return R32(kState) == kInLevel && !Dilating() && (Talking() || ((bars == 1 || bars == 2) && R8(kLocked)));
}
// until it has given everything back. The last boss is fought under such a camera, so one counts only while it holds the player
bool SceneLeft() { return R32(kState) == kInLevel && (Talking() || R32(kBars) || (CameraPlays() && R8(kLocked))); }

// 0 to 1 is only the part of the screen every television shows
void Black(X86Context& ctx) {
    uint32_t r = R32(kRenderer);
    CallThis(ctx, r, R32(R32(r) + 0x12C), {0xFFFFFFFFu, F(-1), F(-1), F(2), F(2), 0, 0, 0, F(1), F(1), 0, 0, 0, 0, 0});
}

void StartRun() {
    g_run = Run::Black;
    g_began = Now();
    g_game = g_free = 0;
    g_frames = 0;
    g_quiet_until = 1e18;
    audio::SetMuted(true);
    g_prompt.Begin();
    keyboard::Hold();  // the button must not do anything in the game after
    LOGR("skip: scene %X, shot %d, bars %u, camera %u", Talking() ? R32(R32(kTalk + 4 + R32(kTalkScene) * 4)) : 0,
         int(R32(kTalkShot)), R32(kBars), R32(kCamera));
}

void EndRun(Run next) {
    if (g_run == Run::Last || g_run == Run::Off) return;
    g_run = next;
    g_quiet_until = Now() + kQuiet;
    LOGR("skip: %u frames, %.1f s of the game in %.2f s", g_frames, g_game, Now() - g_began);
}

// The voices are in real time and would hold the scene up. Without one a shot lasts as long as its cameras, but its
// clock starts with the voice
void HurryTalk(X86Context& ctx) {
    if (!Talking() || int32_t(R32(kTalkShot)) < 0) return;
    CallThis(ctx, kTalk, 0x149AF0);
    if (std::bit_cast<float>(R32(kTalkTime)) <= 0) W32(kTalkTime, F(0.0001f));
}

bool Film() {  // a story film: the logos, the demo's and the ones of the Extras menu stop at any press as they always did
    uint32_t state = R32(kState);
    if (state == kFilmInLevel) return true;
    if (state != kFilmBefore) return false;
    // its state's own data: the next state, then the film's name
    uint32_t data = R32(R32(kStates) + 0x1718 + kFilmBefore * 4);
    return data && R32(data) != kExtras;
}

}  // namespace

namespace skip {

bool Silent() { return Now() < g_quiet_until; }

bool FrameBegun(float& step) {
    g_frame++;
    if (g_run == Run::Off) return false;
    if (g_run == Run::Last) {
        g_run = Run::Off;
        gpu::g_unseen = 0;
        return false;
    }
    // scenes follow one another with a few frames between them
    g_free = SceneLeft() ? 0 : g_free + kStep;
    if (R32(kState) != kInLevel || Dilating() || g_free > kBetween || Now() - g_began > kLongest) EndRun(Run::Last);
    else g_run = g_run == Run::Black ? Run::Black2 : Run::Fast;
    gpu::g_unseen = g_run == Run::Fast ? gpu::kNoDraws | gpu::kNoPicture : g_run == Run::Last ? gpu::kNoPicture : 0u;
    step = kStep;
    g_game += step;
    g_frames++;
    return true;
}

void Loading() {
    if (g_run == Run::Off) return;
    EndRun(Run::Last);
    g_run = Run::Off;
    gpu::g_unseen = 0;
}

void DrawOverFilm(X86Context& ctx) {
    if (Film()) g_prompt.Draw(ctx);
}

}  // namespace skip

X86_EXTERN_FUNC(__imp__sub_0014B1D0);

// thiscall (seconds): a frame of the conversations, the last of the story's to be drawn
X86_FUNC(sub_0014B1D0) {
    // a scene already seen could be skipped with one press of Y; now all of them can, with the same longer one
    if (Talking()) R8(R32(kTalk + 4 + R32(kTalkScene) * 4) + kSeen) = 0;
    if (g_run != Run::Off && g_run != Run::Last) HurryTalk(ctx);
    __imp__sub_0014B1D0(ctx, base);
    if (g_run == Run::Off && SceneOn()) {
        if (g_prompt.Update()) StartRun();
        else g_prompt.Draw(ctx);
    }
    if (g_run == Run::Black || g_run == Run::Black2) {
        Black(ctx);
        gpu::g_unseen = gpu::kNoDraws;  // the texts still to come
    }
}

X86_EXTERN_FUNC(__imp__sub_00103E50);

// (flags): between two frames of a film; bit 0 lets a press stop it, bit 1 forbids it. 0 stops it
X86_FUNC(sub_00103E50) {
    uint32_t flags = R32(ctx.esp + 4);
    if (!(flags & 1) || (flags & 2) || !Film()) return __imp__sub_00103E50(ctx, base);
    W32(ctx.esp + 4, flags | 2);
    __imp__sub_00103E50(ctx, base);  // reads the controller
    if (!g_prompt.Update()) return;
    keyboard::Hold();
    g_prompt.Begin();
    LOGR("skip: film");
    ctx.eax = 0;
}
