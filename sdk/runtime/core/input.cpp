// controllers through SDL: Xbox, PlayStation and Switch pads read into the console controller's report
#include "core/input.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <iterator>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>

#include "app/app.h"
#include "core/log.h"

namespace input {

namespace {

// a controller takes the lowest free port when it is plugged in and keeps it until it is unplugged
std::mutex g_lock;
bool g_sdl = false;
SDL_Gamepad* g_pads[4] = {};
int g_used = -1;  // the port last used
std::atomic<bool> g_playstation{false};

// The kind goes with the port; with none connected the last one stays, as the title may ask for it back
void Use(int port) {
    if (port < 0 || !g_pads[port]) return;
    g_used = port;
    SDL_GamepadType t = SDL_GetGamepadType(g_pads[port]);
    g_playstation = t == SDL_GAMEPAD_TYPE_PS3 || t == SDL_GAMEPAD_TYPE_PS4 || t == SDL_GAMEPAD_TYPE_PS5;
}

bool Active(const Pad& p) {
    for (uint8_t v : p.analog)
        if (v > 64) return true;
    for (int16_t v : {p.lx, p.ly, p.rx, p.ry})
        if (std::abs(int(v)) > 16000) return true;
    return p.buttons != 0;
}

void AddPad(SDL_JoystickID id) {
    for (SDL_Gamepad* pad : g_pads)
        if (pad && SDL_GetGamepadID(pad) == id) return;
    SDL_Gamepad** slot = std::find(std::begin(g_pads), std::end(g_pads), nullptr);
    if (slot == std::end(g_pads)) return;
    *slot = SDL_OpenGamepad(id);
    const char* name = *slot ? SDL_GetGamepadName(*slot) : SDL_GetError();
    LOGI("input: controller %d %s: %s", int(slot - g_pads) + 1, *slot ? "plugged in" : "failed to open", name ? name : "");
    if (*slot) Use(int(slot - g_pads));
}

void RemovePad(SDL_JoystickID id) {
    for (int i = 0; i < 4; i++) {
        if (!g_pads[i] || SDL_GetGamepadID(g_pads[i]) != id) continue;
        SDL_CloseGamepad(g_pads[i]);
        g_pads[i] = nullptr;
        LOGI("input: controller %d unplugged", i + 1);
        if (g_used != i) continue;
        g_used = -1;
        for (int other = 0; other < 4; other++)
            if (g_used < 0) Use(other);
    }
}

// The motors run until set again. With a length SDL repeats the order, without it some controllers stop by themselves
// after seconds; the title sets a lasting rumble again long before this one ends.
constexpr uint32_t kRumbleMs = 0xFFFF;

struct Motors {
    uint16_t left = 0, right = 0;
};
Motors g_motors[4];  // as the title last set them
Motors g_sent[4];    // as the controllers were last told
bool g_rumble_held = false;
uint64_t g_test_end = 0;  // a test rumble runs until then, 0 none

// every order to a motor goes through here. Test runs log it instead: nobody's controller moves
void Send(int port, Motors m, uint32_t ms = kRumbleMs) {
    static const bool quiet = std::getenv("ALTERECHO_NO_MOTORS") || std::getenv("ALTERECHO_OFFSCREEN");
    static const bool log = quiet || std::getenv("ALTERECHO_LOG_INPUT");
    if (log && (m.left != g_sent[port].left || m.right != g_sent[port].right))
        LOGR("motors %d: %u %u%s", port + 1, m.left, m.right, quiet ? " (not moved)" : "");
    g_sent[port] = m;
    if (!quiet && g_pads[port]) SDL_RumbleGamepad(g_pads[port], m.left, m.right, ms);
}

// the motors back as the title left them
void EndTest() {
    g_test_end = 0;
    for (int i = 0; i < 4; i++) Send(i, g_rumble_held ? Motors{} : g_motors[i]);
}

// once a millisecond at most, however many ports and threads read
void UpdatePads() {
    static uint64_t last = 0;
    uint64_t now = SDL_GetTicks();
    if (!g_sdl || now == last) return;
    last = now;
    if (g_test_end && now >= g_test_end) EndTest();
    SDL_PumpEvents();
    SDL_Event e;
    while (SDL_PeepEvents(&e, 1, SDL_GETEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST) == 1) {
        if (e.type == SDL_EVENT_GAMEPAD_ADDED) AddPad(e.gdevice.which);
        else if (e.type == SDL_EVENT_GAMEPAD_REMOVED) RemovePad(e.gdevice.which);
    }
}

}  // namespace

void Init() {
    if (g_sdl) return;  // started already for the game code window
    // WGI reads the triggers apart and HIDAPI takes PlayStation and Switch pads. Reads come from the guest's threads,
    // so SDL's own thread takes the device notices.
    SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_WGI, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "0");
    SDL_SetHint(SDL_HINT_XINPUT_ENABLED, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_DIRECTINPUT, "0");
    if (!SDL_Init(SDL_INIT_GAMEPAD)) {
        LOGE("input: SDL failed to start, no controllers: %s", SDL_GetError());
        return;
    }
    int v = SDL_GetVersion();
    LOGI("input: SDL %d.%d.%d", SDL_VERSIONNUM_MAJOR(v), SDL_VERSIONNUM_MINOR(v), SDL_VERSIONNUM_MICRO(v));
    std::lock_guard lock(g_lock);
    g_sdl = true;
    int count = 0;
    if (SDL_JoystickID* ids = SDL_GetGamepads(&count)) {
        for (int i = 0; i < count; i++) AddPad(ids[i]);
        SDL_free(ids);
    }
}

Pad Poll(int port) {
    Pad p;
    {
        std::lock_guard lock(g_lock);
        UpdatePads();
        if (SDL_Gamepad* pad = port >= 0 && port < 4 ? g_pads[port] : nullptr) {
            p.connected = true;
            constexpr SDL_GamepadButton kButtons[] = {
                SDL_GAMEPAD_BUTTON_DPAD_UP,   SDL_GAMEPAD_BUTTON_DPAD_DOWN,  SDL_GAMEPAD_BUTTON_DPAD_LEFT,
                SDL_GAMEPAD_BUTTON_DPAD_RIGHT, SDL_GAMEPAD_BUTTON_START,     SDL_GAMEPAD_BUTTON_BACK,
                SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK};
            for (int i = 0; i < 8; i++) p.buttons |= uint16_t(SDL_GetGamepadButton(pad, kButtons[i]) << i);
            // A B X Y black white
            constexpr SDL_GamepadButton kAnalog[] = {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST,
                                                     SDL_GAMEPAD_BUTTON_WEST,  SDL_GAMEPAD_BUTTON_NORTH,
                                                     SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER};
            for (int i = 0; i < 6; i++) p.analog[i] = SDL_GetGamepadButton(pad, kAnalog[i]) ? 0xFF : 0;
            auto axis = [&](SDL_GamepadAxis a) { return int(SDL_GetGamepadAxis(pad, a)); };
            // 0 to 32767 into 0 to 255
            p.analog[6] = uint8_t(std::max(axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER), 0) >> 7);
            p.analog[7] = uint8_t(std::max(axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER), 0) >> 7);
            // SDL's sticks have y down
            // not plain negation: -32768 has no positive
            p.lx = int16_t(axis(SDL_GAMEPAD_AXIS_LEFTX));
            p.ly = int16_t(-1 - axis(SDL_GAMEPAD_AXIS_LEFTY));
            p.rx = int16_t(axis(SDL_GAMEPAD_AXIS_RIGHTX));
            p.ry = int16_t(-1 - axis(SDL_GAMEPAD_AXIS_RIGHTY));
            if (port != g_used && Active(p)) Use(port);
        }
    }
    if (app::kGame.pad) app::kGame.pad(port, p);
    return p;
}

bool AnyController() {
    static const bool none = std::getenv("ALTERECHO_NO_PAD") != nullptr;  // for tests
    return !none && SDL_HasGamepad();
}

bool PlayStationController() {
    using Change = std::pair<double, bool>;
    static const std::vector<Change> pretend = [] {
        std::vector<Change> v;
        const char* text = std::getenv("ALTERECHO_PRETEND_PAD");
        std::stringstream all(text ? text : "");
        for (std::string one; std::getline(all, one, ';');) {
            size_t space = one.find(' ');
            double at = space == std::string::npos ? 0 : std::atof(one.c_str());
            std::string name = space == std::string::npos ? one : one.substr(space + 1);
            if (name == "playstation" || name == "xbox") v.push_back({at, name == "playstation"});
        }
        return v;
    }();
    if (pretend.empty()) return g_playstation;
    double t = double(SDL_GetTicks()) / 1000;
    bool playstation = false;
    for (auto [at, is] : pretend)
        if (t >= at) playstation = is;
    return playstation;
}

uint16_t HeldOnAnyController() {
    constexpr std::pair<SDL_GamepadButton, uint16_t> kFaceButtons[] = {
        {SDL_GAMEPAD_BUTTON_SOUTH, 0x1000}, {SDL_GAMEPAD_BUTTON_EAST, 0x2000},
        {SDL_GAMEPAD_BUTTON_WEST, 0x4000},  {SDL_GAMEPAD_BUTTON_NORTH, 0x8000}};
    std::lock_guard lock(g_lock);
    UpdatePads();
    uint16_t held = 0;
    for (SDL_Gamepad* pad : g_pads)
        for (auto [button, mask] : kFaceButtons)
            if (pad && SDL_GetGamepadButton(pad, button)) held |= mask;
    return held;
}

void Rumble(int port, uint16_t left, uint16_t right) {
    if (app::kGame.rumble) app::kGame.rumble(port, left, right);
    if (port < 0 || port >= 4) return;
    std::lock_guard lock(g_lock);
    g_motors[port] = {left, right};
    if (!g_rumble_held && !g_test_end) Send(port, g_motors[port]);
}

bool Rumbling() {
    std::lock_guard lock(g_lock);
    for (const Motors& m : g_motors)
        if (m.left || m.right) return true;
    return false;
}

void HoldRumble(bool hold) {
    std::lock_guard lock(g_lock);
    if (g_rumble_held == hold) return;
    g_rumble_held = hold;
    g_test_end = 0;
    static const bool log = std::getenv("ALTERECHO_LOG_INPUT") != nullptr;
    if (log) LOGR("motors %s", hold ? "held" : "let go");
    for (int i = 0; i < 4; i++) Send(i, hold ? Motors{} : g_motors[i]);
}

void TestRumble(uint16_t strength, uint32_t ms) {
    std::lock_guard lock(g_lock);
    if (g_rumble_held) return;
    static const bool log = std::getenv("ALTERECHO_LOG_INPUT") != nullptr;
    if (log) LOGR("motors test %u for %u ms", strength, ms);
    g_test_end = SDL_GetTicks() + ms;
    for (int i = 0; i < 4; i++)
        if (g_pads[i]) Send(i, {strength, strength}, ms);
}

void StopTestRumble() {
    std::lock_guard lock(g_lock);
    if (g_test_end) EndTest();
}

void StopMotors() {
    bool ran = false;
    {
        std::lock_guard lock(g_lock);
        g_rumble_held = true;
        g_test_end = 0;
        for (int i = 0; i < 4; i++) {
            ran |= g_sent[i].left || g_sent[i].right;
            Send(i, {});
        }
    }
    if (ran) SDL_Delay(50);  // some controllers are told by a thread of SDL's
}

}  // namespace input
