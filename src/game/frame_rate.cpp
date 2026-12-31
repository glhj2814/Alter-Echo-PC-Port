// What the game still ties to 60 frames a second (docs/high_frame_rate.md). Its step is the measured length of the
// last frame, so most of it runs at any rate as it is; these few places count frames or vertical blanks instead.
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>

#include "common/options.h"
#include "core/log.h"
#include "game/skip.h"
#include "game/ultrawide.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

using kernel::R32;
using kernel::W32;

namespace {

constexpr uint32_t kLastFrame = 0x1E7BE0;  // float, seconds

float F32(uint32_t va) { return std::bit_cast<float>(R32(va)); }

uint32_t g_ticks = 1;  // the console's 60ths of a second this frame counts as: 0 to 2, 1 at 60 fps, 2 at 30 fps
float g_due = 0;       // part of the next one already passed

void NextFrame() {
    uint32_t bits = R32(kLastFrame);
    float seconds;
    std::memcpy(&seconds, &bits, 4);
    g_due += seconds * 60;
    // a quarter early is on time: a frame at a 60 cap is never exactly 1/60 s
    g_ticks = g_due >= 1.75f ? 2 : g_due >= 0.75f ? 1 : 0;
    if (g_ticks) g_due = std::clamp(g_due - float(g_ticks), -0.25f, 0.5f);
}

// ---- Time Dilation

constexpr uint32_t kStep = 0x1E8F90;                  // seconds, the step the whole game gets
constexpr uint32_t kDilation = 0x5416B0 + 0x9C;       // its state
constexpr uint32_t kGridUp = 2, kAttacks = 3;
uint32_t g_beats = 0;
bool g_cut = false;  // a press ended the attacks early

float DilationSpeed() { return float(pc::g_dilation_speed) / 100; }

// One line in the log for the grid and one for its attacks, with the time by the PC's clock and by the game's
void LogDilation(uint32_t state, float step) {
    static uint32_t last = 0, frames = 0;
    static double began = 0, game = 0;
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (state != last) {
        if ((last == kGridUp || last == kAttacks) && now > began)
            LOGR("Time Dilation: %s %.2f s, %.2f s of the game, %u beats, %.0f fps, speed %u%%%s", last == kGridUp ? "grid" : "attacks",
                 now - began, game, g_beats, frames / (now - began), pc::g_dilation_speed.load(),
                 g_cut ? ", cut short by a press" : "");
        g_cut = false;
        last = state;
        began = now;
        game = 0;
        frames = g_beats = 0;
    } else {
        game += step;
        frames++;
    }
}

}  // namespace

// End of a frame, thiscall (.., .., colour, float* before, float* length, bool wait). In cutscenes a frame shorter than
// 25 ms waits for the console's vertical blank once one was longer, which held them to a 60 Hz clock of its own beside
// the frame rate cap.
X86_EXTERN_FUNC(__imp__sub_0005C8C0);
X86_FUNC(sub_0005C8C0) {
    const uint32_t length = R32(ctx.esp + 0x14);
    W32(ctx.esp + 0x18, 0);
    __imp__sub_0005C8C0(ctx, base);
    if (float step; skip::FrameBegun(step)) {
        uint32_t bits;
        std::memcpy(&bits, &step, 4);
        W32(kLastFrame, bits);
        if (length) W32(length, bits);
    }
    // the grid and its attacks at the player's speed: the game's whole step, so that all of it keeps together
    if (length == kStep) {
        const uint32_t state = R32(kDilation);
        if (state == kGridUp || state == kAttacks) W32(kStep, std::bit_cast<uint32_t>(F32(kStep) * DilationSpeed()));
        LogDilation(state, F32(kStep));
    }
    NextFrame();
    ultrawide::FrameBegun();
}

// The player's animation in the air changes after 61 frames of falling, counted here. The original adds one and compares
// with >, so starting it off by one either way is safe
X86_EXTERN_FUNC(__imp__sub_000D58B0);
X86_FUNC(sub_000D58B0) {
    constexpr uint32_t kFallen = 0x42C520;
    const uint32_t n = R32(kFallen), from = n + g_ticks - 1;
    if (from != n) W32(kFallen, from);
    __imp__sub_000D58B0(ctx, base);
    if (from != n && R32(kFallen) == from) W32(kFallen, n);  // nothing counted
}

// Loading, thiscall: draws the loading screen when two vertical blanks have passed since the last drawing began. At a 30
// fps cap the drawing itself takes that long, so it was drawn at every call and loading hardly got any time. After a
// drawing that long, loading now gets at least as much time as the drawing took.
X86_EXTERN_FUNC(__imp__sub_0011C930);
X86_FUNC(sub_0011C930) {
    constexpr uint32_t kBlanks = 0x265364;  // counts the console's vertical blanks
    static uint32_t end = 0, took = 0;      // of the last drawing
    const uint32_t draw_at = ctx.ecx + 0x910, begin = R32(kBlanks), draw = R32(draw_at);
    if (!draw) return __imp__sub_0011C930(ctx, base);  // things loaded during play
    skip::Loading();
    if (took >= 2 && begin - end < std::min(took, 60u)) {
        W32(draw_at, 0);
        __imp__sub_0011C930(ctx, base);
        W32(draw_at, draw);
        return;
    }
    __imp__sub_0011C930(ctx, base);
    if (uint32_t now = R32(kBlanks); now != begin) {
        end = now;
        took = now - begin;
    }
}

// The Time Dilation grid, thiscall (buttons): waits for the cursor to arrive, the last part of a beat. Every other part
// hands the time it ran over to the next one, but this one drops it: a frame and a half on average. So a beat was as long
// as the grid's speed says plus 25 ms at the console's 60 frames a second, and only 6 ms at 240, up to 5 % too fast.
// The cursor now rests until the beat is as long as it was on the console.
X86_EXTERN_FUNC(__imp__sub_00139C70);
X86_FUNC(sub_00139C70) {
    constexpr float kConsole = 59.94f;
    const uint32_t grid = ctx.ecx, moving = R32(grid + 0x18) + 0x4478;
    const uint32_t was = R32(moving);
    if (was & 0xFF) return __imp__sub_00139C70(ctx, base);
    const float passed = F32(grid + 4), length = F32(grid + 8), beat = F32(grid + 0x2F4);
    const float rest = (std::ceil(beat * kConsole - 0.01f) + 1) / kConsole - beat;
    // to the nearest frame. Frames as long as the console's never wait: their own rounding is that rest
    if (!(passed + F32(kStep) / 2 < length + rest)) {
        g_beats++;
        return __imp__sub_00139C70(ctx, base);
    }
    W32(moving, was | 1);  // still on its way; the button that leaves the grid works as ever
    __imp__sub_00139C70(ctx, base);
    W32(moving, was);
}

// A frame of the attacks, thiscall (seconds, buttons): a new press of a face button or the D-pad ends them early from
// 0.75 s on, as on the console. One that is only still held does not. For the log
X86_EXTERN_FUNC(__imp__sub_00135C00);
X86_FUNC(sub_00135C00) {
    constexpr uint32_t kPressed = 0x10, kOver = 0x12;
    const uint32_t attacks = ctx.ecx, buttons = R32(ctx.esp + 8);
    const bool on = R32(attacks) != kOver;
    __imp__sub_00135C00(ctx, base);
    if (on && (buttons & kPressed) && R32(attacks) == kOver) g_cut = true;
}

// (sound, seconds): fits a sound of the grid or of its attacks to a beat, whose seconds are the game's
X86_EXTERN_FUNC(__imp__sub_0006FCD0);
X86_FUNC(sub_0006FCD0) {
    W32(ctx.esp + 8, std::bit_cast<uint32_t>(F32(ctx.esp + 8) / DilationSpeed()));
    __imp__sub_0006FCD0(ctx, base);
}
