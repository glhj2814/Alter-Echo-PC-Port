// Pause on focus loss: the title's thread waits while the window is in the background or minimized, its sound and
// clocks stopped with it
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdlib>
#include <cstring>

#include "app/app.h"
#include "audio/audio.h"
#include "core/input.h"
#include "kernel/kernel.h"

namespace xnet {
bool InSession();  // xdk/xnet.cpp
}  // namespace xnet

namespace app {

namespace {

constexpr DWORD kPollMs = 20;

// for tests, where a window off-screen is never in front: ALTERECHO_AWAY="from to" (seconds after the first look) or
// "rumble seconds" (from each of the first three times a motor comes on) says when it counts as not in front
bool SentAway(const char* text) {
    static const uint64_t start = GetTickCount64();
    uint64_t now = GetTickCount64();
    char* rest;
    if (std::strncmp(text, "rumble ", 7) == 0) {
        static uint64_t until = 0;
        static int times = 0;
        static bool was = false;
        bool on = input::Rumbling();
        if (on && !was && times < 3) times++, until = now + uint64_t(std::strtod(text + 7, nullptr) * 1000);
        was = on;
        return now < until;
    }
    double from = std::strtod(text, &rest), to = std::strtod(rest, nullptr);
    double t = double(now - start) / 1000;
    return t >= from && t < to;
}

bool ShouldPause() {
    static const char* away = std::getenv("ALTERECHO_AWAY");
    if (away) return Get().pause_on_focus_loss && SentAway(away);
    // for tests: an off-screen run that is never in front must not stand still
    static const bool never = std::getenv("ALTERECHO_NO_PAUSE") != nullptr;
    if (never) return false;
    // the other consoles in a network game would time out
    if (!Get().pause_on_focus_loss || xnet::InSession()) return false;
    // a window still hidden is opened by this same thread
    HWND hwnd = static_cast<HWND>(Window());
    if (!hwnd || !IsWindowVisible(hwnd)) return false;
    return GetForegroundWindow() != hwnd || IsIconic(hwnd);
}

}  // namespace

void WaitForFocus() {
    if (!ShouldPause()) return;
    audio::SetPaused(true);
    input::HoldRumble(true);
    kernel::HoldGuestTime(true);
    while (ShouldPause()) Sleep(kPollMs);
    kernel::HoldGuestTime(false);
    input::HoldRumble(false);
    audio::SetPaused(false);
}

}  // namespace app
