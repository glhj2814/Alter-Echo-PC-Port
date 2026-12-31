#include "keyboard.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <toml++/toml.hpp>

#include "app/app.h"
#include "app/panel.h"
#include "core/input.h"
#include "core/log.h"
#include "kernel/kernel.h"

#include "game/orbit_camera.h"
#include "options.h"

namespace keyboard {

constexpr Info kControls[kCount] = {
    {"up", "D-pad up", VK_UP},          {"down", "D-pad down", VK_DOWN},      {"left", "D-pad left", VK_LEFT},
    {"right", "D-pad right", VK_RIGHT}, {"start", "Menu", VK_RETURN},         {"back", "View", VK_TAB},
    {"lthumb", "Left stick press", 'C'}, {"rthumb", "Right stick press", 'V'}, {"a", "A", VK_SPACE},
    {"b", "B", 'F'},                    {"x", "X", 'Q'},                      {"y", "Y", 'E'},
    {"black", "RB", 'R'},               {"white", "LB", 'T'},                 {"lt", "LT", VK_LSHIFT},
    {"rt", "RT", VK_LCONTROL},            {"lup", "Move up", 'W'},            {"ldown", "Move down", 'S'},
    {"lleft", "Move left", 'A'},        {"lright", "Move right", 'D'},        {"rup", "Camera up", 'I'},
    {"rdown", "Camera down", 'K'},      {"rleft", "Camera left", 'J'},        {"rright", "Camera right", 'L'}};

namespace {

// ---- keys: a name for the settings file and one for the screen, neither following the keyboard layout

struct KeyInfo {
    int key;
    const char* name;
    const wchar_t* shown;
};
constexpr KeyInfo kKeys[] = {
    {VK_LBUTTON, "mouse1", L"Left mouse"},    {VK_RBUTTON, "mouse2", L"Right mouse"},
    {VK_MBUTTON, "mouse3", L"Middle mouse"},  {VK_XBUTTON1, "mouse4", L"Mouse 4"},
    {VK_XBUTTON2, "mouse5", L"Mouse 5"},      {VK_SPACE, "space", L"Space"},
    {VK_RETURN, "enter", L"Enter"},           {VK_TAB, "tab", L"Tab"},
    {VK_BACK, "backspace", L"Backspace"},     {VK_CAPITAL, "capslock", L"Caps Lock"},
    {VK_LSHIFT, "lshift", L"Left Shift"},     {VK_RSHIFT, "rshift", L"Right Shift"},
    {VK_LCONTROL, "lctrl", L"Left Ctrl"},     {VK_RCONTROL, "rctrl", L"Right Ctrl"},
    {VK_LMENU, "lalt", L"Left Alt"},          {VK_RMENU, "ralt", L"Right Alt"},
    {VK_UP, "up", L"Up arrow"},               {VK_DOWN, "down", L"Down arrow"},
    {VK_LEFT, "left", L"Left arrow"},         {VK_RIGHT, "right", L"Right arrow"},
    {VK_INSERT, "insert", L"Insert"},         {VK_DELETE, "delete", L"Delete"},
    {VK_HOME, "home", L"Home"},               {VK_END, "end", L"End"},
    {VK_PRIOR, "pageup", L"Page Up"},         {VK_NEXT, "pagedown", L"Page Down"},
    {VK_NUMLOCK, "numlock", L"Num Lock"},     {VK_SCROLL, "scrolllock", L"Scroll Lock"},
    {VK_PAUSE, "pause", L"Pause"},            {VK_MULTIPLY, "multiply", L"Num *"},
    {VK_ADD, "add", L"Num +"},                {VK_SUBTRACT, "subtract", L"Num -"},
    {VK_DECIMAL, "decimal", L"Num ."},        {VK_DIVIDE, "divide", L"Num /"},
    {VK_OEM_1, "semicolon", L";"},            {VK_OEM_PLUS, "equals", L"="},
    {VK_OEM_COMMA, "comma", L","},            {VK_OEM_MINUS, "minus", L"-"},
    {VK_OEM_PERIOD, "period", L"."},          {VK_OEM_2, "slash", L"/"},
    {VK_OEM_3, "backquote", L"`"},            {VK_OEM_4, "lbracket", L"["},
    {VK_OEM_5, "backslash", L"\\"},           {VK_OEM_6, "rbracket", L"]"},
    {VK_OEM_7, "quote", L"'"},                {VK_OEM_102, "oem102", L"<"},
    {VK_ESCAPE, "escape", L"Esc"},
};

// the host's own keys and the ones Windows keeps
bool Bindable(int vk) {
    if (vk <= 0 || vk >= 0xFF || vk == VK_CANCEL || vk == VK_ESCAPE) return false;
    if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU) return false;  // the left or right one is what counts
    return vk != VK_F3 && vk != VK_F4 && vk != VK_F10 && vk != VK_LWIN && vk != VK_RWIN && vk != VK_SNAPSHOT;
}
bool IsMouse(int vk) { return vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON || vk == VK_XBUTTON1 || vk == VK_XBUTTON2; }

std::string StableName(int vk) {
    if (vk >= 'A' && vk <= 'Z') return std::string(1, char(vk - 'A' + 'a'));
    if (vk >= '0' && vk <= '9') return std::string(1, char(vk));
    if (vk >= VK_F1 && vk <= VK_F24) return "f" + std::to_string(vk - VK_F1 + 1);
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return "numpad" + std::to_string(vk - VK_NUMPAD0);
    for (const KeyInfo& k : kKeys)
        if (k.key == vk) return k.name;
    char name[8];
    std::snprintf(name, sizeof(name), "vk_%02x", vk & 0xFF);
    return name;
}

int KeyByName(std::string name) {
    for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
    for (int vk = 1; vk < 0xFF; vk++)
        if (StableName(vk) == name) return vk;
    return 0;
}

// ---- state

std::atomic<int> g_key[kCount];
std::atomic<int> g_source[kPadControls];
const bool g_defaults = (ResetKeys(), ResetPad(), true);

std::atomic<bool> g_menu{false}, g_capture{false}, g_hold{false};
input::Pad g_raw;  // the controller's own, before anything; the game's main thread
bool g_script_key[256] = {};
bool g_key_was[256] = {};
uint32_t g_pad_was = 0;

HWND Game() { return static_cast<HWND>(app::Window()); }
bool Test() {
    static const bool test = std::getenv("ALTERECHO_OFFSCREEN") != nullptr;
    return test;
}
// a test run never reads the real keyboard or mouse of whoever is using the PC
bool Focused() { return !Test() && GetForegroundWindow() == Game() && !IsIconic(Game()); }

// ---- mouse camera: the pointer is held and hidden only while playing

std::atomic<bool> g_mouse_on{false};
std::atomic<long> g_dx{0}, g_dy{0};

void ReleaseMouse() {
    if (!g_mouse_on.exchange(false)) return;
    if (!Test()) ClipCursor(nullptr);
    LOGR("mouse camera: pointer released");
}

int Value(const input::Pad& p, int c);
void Press(input::Pad& p, int c, int v = 255);

bool Playing() { return kernel::R32(0x1E7BF0) == 0x19; }  // the game's state: in a level, not in a menu

// The game's Pitch Axis turns round only the aim of the gun form, where the right stick zooms. The port has it turn
// the camera round too, everywhere else.
constexpr uint32_t kPitchInverted = 0x42C2F8;
std::atomic<uint64_t> g_gun_at{0};
bool Gun() { return GetTickCount64() - g_gun_at < 100; }
bool Inverted() { return pc::g_invert_y || *static_cast<uint8_t*>(kernel::HostPtr(kPitchInverted)); }
bool InvertY() { return Inverted() && !Gun(); }

// what of the right stick's travel the game's camera answers to, found by trying: nothing before the one, full
// speed from about the other
constexpr double kCameraStart = 0.42, kCameraFull = 0.70;

// ---- the Modern controls

constexpr uint32_t kPlayer = 0x2500A0, kPlayerState = 0x42C310, kGunForm = 0x2A59, kInGunNode = 0xD;
constexpr uint32_t kDilation = 0x5416B0 + 0x9C, kNoDilation = 5;  // the Time Dilation screen's state

// RB and LB morph, RT is X and LT guards in every form, so that no button changes its meaning with a morph. Only the
// gun form's D-pad differs: left and right change guns there
constexpr int kFormLayout[kPadControls] = {Up, Down, Left, Right, Start, Back, LThumb, RThumb, A, B, X, Y,
                                           RTrig, LTrig, White, X};

int Target(int control, Layout layout) {
    if (layout == Layout::Plain) return control;
    if (layout == Layout::Gun && (control == Left || control == Right)) return Black;
    return kFormLayout[control];
}

// A control held while the layout changes and that means something else in the new one does nothing until it is let go:
// the D-pad that looked at an enemy must not change guns there
void Arrange(input::Pad& pad, Layout layout) {
    static Layout last = Layout::Plain;
    static uint32_t stale = 0;
    for (int i = 0; i < kPadControls; i++) {
        bool down = Value(pad, i) > 0;
        if (!down) stale &= ~(1u << i);
        else if (Target(i, layout) != Target(i, last)) stale |= 1u << i;
    }
    last = layout;
    if (layout == Layout::Plain && !stale) return;
    input::Pad from = pad;
    pad.buttons = 0;
    std::fill(std::begin(pad.analog), std::end(pad.analog), uint8_t(0));
    for (int i = 0; i < kPadControls; i++)
        if (!(stale >> i & 1)) Press(pad, Target(i, layout), Value(from, i));
    if (layout == Layout::Node) std::swap(pad.lx, pad.rx), std::swap(pad.ly, pad.ry);  // the right stick aims
}

// ---- the Modern camera

std::atomic<uint64_t> g_look_at{0};  // when it last asked
bool Looking() { return GetTickCount64() - g_look_at < 100; }
Look g_look;

// the stick from its dead zone, at least a small one, with a curve: slow near the middle, full speed at the edge
void LookStick(double x, double y) {
    constexpr double kLeastZone = 0.10;
    double m = std::hypot(x, y), to = m > 0 ? orbit::StickCurve(m, pc::g_dead_right ? 0.0 : kLeastZone) / m : 0;
    g_look.x = x * to;
    g_look.y = y * to;
}

// a deflection for that fraction of the camera's full speed
int16_t CameraStick(double speed, double sign) {
    return int16_t(std::copysign(kCameraStart + std::min(speed, 1.0) * (kCameraFull - kCameraStart), sign) * 32767);
}

// the stick at another sensitivity; at 100% the game gets it as it is
void CameraSpeed(int16_t& x, uint32_t percent) {
    double m = std::abs(int(x)) / 32767.0;
    if (percent == 100 || m <= kCameraStart) return;
    double speed = std::min((m - kCameraStart) / (kCameraFull - kCameraStart), 1.0) * percent / 100.0;
    x = CameraStick(speed, x);
}

void UpdateMouse() {
    // a test run has no focus and must never hold the pointer of whoever is using the PC
    bool want = pc::g_mouse_camera && !g_menu && !g_capture && !app::panel::IsOpen() && Playing() && (Test() || Focused());
    if (!want) {
        ReleaseMouse();
        return;
    }
    if (!g_mouse_on.exchange(true)) {
        g_dx = g_dy = 0;
        LOGR("mouse camera: pointer captured");
        if (!Test()) PostMessageW(Game(), WM_SETCURSOR, WPARAM(Game()), HTCLIENT);
    }
    if (Test()) return;
    RECT r{};
    GetClientRect(Game(), &r);
    POINT c{r.right / 2, r.bottom / 2};
    ClientToScreen(Game(), &c);
    RECT clip{c.x, c.y, c.x + 1, c.y + 1};
    ClipCursor(&clip);
}

// the movement since the last time as a deflection of the right stick; what the camera cannot turn yet waits
void MouseStick(double script_x, double script_y, int16_t& rx, int16_t& ry) {
    constexpr double kFull = 40, kMost = 5 * kFull, kSlowest = 0.1;
    static double at = 0, pending_x = 0, pending_y = 0;
    static int16_t out_x = 0, out_y = 0;
    double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (!g_mouse_on) {
        pending_x = pending_y = 0;
        out_x = out_y = 0;
        at = now;
        return;
    }
    if (now - at >= 0.008) {  // the game asks more than once a frame
        double dt = std::min(now - at, 0.1), speed = pc::g_mouse_speed / 100.0;
        at = now;
        auto stick = [&](double& pending, double counts) {
            pending = std::clamp(pending + counts * speed, -kMost, kMost);
            if (std::abs(pending) < 0.5) return int16_t(0);
            double d = std::clamp(pending / kFull, -1.0, 1.0);
            pending -= d * kFull;
            return CameraStick(std::max(std::abs(d), kSlowest), d);
        };
        out_x = stick(pending_x, double(g_dx.exchange(0)) + script_x * dt);
        out_y = stick(pending_y, -double(g_dy.exchange(0)) - script_y * dt);
    }
    if (out_x) rx = out_x;
    if (out_y) ry = out_y;
}

// the same for the Modern camera, which takes the counts as they are
void MouseLook(double script_x, double script_y) {
    static double at = 0;
    double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    double dt = std::min(now - at, 0.1), x = 0, y = 0;
    at = now;
    if (g_mouse_on) x = double(g_dx.exchange(0)) + script_x * dt, y = -double(g_dy.exchange(0)) - script_y * dt;
    g_look.mouse_x += pc::g_invert_x ? -x : x;
    g_look.mouse_y += Inverted() ? -y : y;
}

// ---- input

bool IsDown(int vk) {
    if (g_script_key[vk & 0xFF]) return true;
    if (!Focused() || !(GetAsyncKeyState(vk) & 0x8000)) return false;
    if (!IsMouse(vk) || g_mouse_on) return true;
    // a click beside the picture is not the game's
    POINT p{};
    RECT r{};
    GetCursorPos(&p);
    ScreenToClient(Game(), &p);
    GetClientRect(Game(), &r);
    return PtInRect(&r, p);
}

void Axis(int16_t& a, int v) { a = int16_t(std::clamp(int(a) + v, -32768, 32767)); }

int Value(const input::Pad& p, int c) { return c <= RThumb ? (p.buttons >> c & 1) * 255 : p.analog[c - A]; }

void Press(input::Pad& p, int c, int v) {
    if (c <= RThumb) {
        if (v > 64) p.buttons |= uint16_t(1 << c);
    } else if (c <= RTrig) p.analog[c - A] = uint8_t(std::max(int(p.analog[c - A]), v));
    else if (c == LeftUp || c == LeftDown) Axis(p.ly, c == LeftUp ? 32767 : -32768);
    else if (c == LeftLeft || c == LeftRight) Axis(p.lx, c == LeftRight ? 32767 : -32768);
    else if (c == RightUp || c == RightDown) Axis(p.ry, c == RightUp ? 32767 : -32768);
    else Axis(p.rx, c == RightRight ? 32767 : -32768);
}

uint32_t PadMask(const input::Pad& p) {
    uint32_t mask = 0;
    for (int i = 0; i < kPadControls; i++)
        if (Value(p, i) > 64) mask |= 1u << i;
    return mask;
}

void DeadZone(int16_t& x, int16_t& y, uint32_t percent) {
    if (!percent) return;
    double zone = percent / 100.0, m = std::hypot(double(x), double(y)) / 32767;
    double to = m <= zone ? 0 : std::min((m - zone) / (1 - zone), 1.0) / m;
    x = int16_t(std::clamp(x * to, -32768.0, 32767.0));
    y = int16_t(std::clamp(y * to, -32768.0, 32767.0));
}

// ---- the script

struct Step {
    enum What { Button, Key, Stick, Mouse } what;
    double at;
    int control;
    double hold, value;
};

const std::vector<Step>& Script() {
    static const std::vector<Step> steps = [] {
        std::vector<Step> v;
        const char* text = std::getenv("ALTERECHO_INPUT");
        std::stringstream all(text ? text : "");
        for (std::string one; std::getline(all, one, ';');) {
            std::stringstream s(one);
            Step step{Step::Button, 0, -1, 0.15, 0};
            std::string name;
            if (!(s >> step.at >> name)) continue;
            if (!(s >> step.hold)) step.hold = 0.15;
            std::string value;
            if (size_t colon = name.find(':'); colon != std::string::npos) {
                value = name.substr(colon + 1);
                name.resize(colon);
            }
            step.value = std::atof(value.c_str());
            if (name == "key") {
                step.what = Step::Key;
                step.control = KeyByName(value);
                if (!step.control) continue;
            } else if (name == "lx" || name == "ly" || name == "rx" || name == "ry") {
                step.what = Step::Stick;
                step.control = (name[0] == 'r') * 2 + (name[1] == 'y');
            } else if (name == "mx" || name == "my") {
                step.what = Step::Mouse;
                step.control = name[1] == 'y';
            } else {
                for (int i = 0; i < kCount; i++)
                    if (name == kControls[i].name) step.control = i;
                if (step.control < 0) continue;
            }
            v.push_back(step);
        }
        if (!v.empty()) LOGR("Scripted input: %d steps", int(v.size()));
        return v;
    }();
    return steps;
}

// ALTERECHO_LOG_INPUT=1 logs what the game is given, each time it changes
void LogPad(const input::Pad& p) {
    static const bool log = std::getenv("ALTERECHO_LOG_INPUT") != nullptr;
    static std::string last;
    if (!log) return;
    std::string now = "buttons " + std::to_string(p.buttons) + " analog";
    for (uint8_t a : p.analog) now += " " + std::to_string(a);
    now += " sticks " + std::to_string(p.lx) + " " + std::to_string(p.ly) + " " + std::to_string(p.rx) + " " + std::to_string(p.ry);
    if (now != last) LOGR("pad, state %02X: %s", kernel::R32(0x1E7BF0), now.c_str());
    last = now;
}

}  // namespace

bool Poll(int port, input::Pad& pad) {
    if (port != 0) return false;
    bool used = false;
    input::Pad own = pad;
    double mouse[2] = {};
    if (!Script().empty()) {
        static const bool as_keys = std::getenv("ALTERECHO_INPUT_KEYS") != nullptr;
        using clock = std::chrono::steady_clock;
        static const clock::time_point start = clock::now();
        double t = std::chrono::duration<double>(clock::now() - start).count();
        std::fill(std::begin(g_script_key), std::end(g_script_key), false);
        for (const Step& s : Script()) {
            if (t < s.at || t >= s.at + s.hold) continue;
            if (s.what == Step::Button) Press(own, s.control), used |= as_keys;
            else if (s.what == Step::Key) g_script_key[s.control] = true;
            else if (s.what == Step::Mouse) mouse[s.control] += s.value;
            else {
                int16_t* axes[] = {&own.lx, &own.ly, &own.rx, &own.ry};
                Axis(*axes[s.control], int(std::clamp(s.value, -1.0, 1.0) * 32767));
            }
        }
    }
    g_raw = own;
    DeadZone(own.lx, own.ly, pc::g_dead_left);
    DeadZone(own.rx, own.ry, pc::g_dead_right);
    bool menu = g_menu, playing = Playing();
    const Layout layout = menu ? Layout::Plain : CurrentLayout();
    if (playing && !menu && pc::g_swap_sticks) std::swap(own.lx, own.rx), std::swap(own.ly, own.ry);

    pad = own;
    pad.connected = true;
    if (!menu) {
        pad.buttons = 0;
        std::fill(std::begin(pad.analog), std::end(pad.analog), uint8_t(0));
        for (int i = 0; i < kPadControls; i++) Press(pad, i, Value(own, g_source[i]));
    }
    for (int i = 0; i < kCount; i++) {
        int vk = g_key[i];
        // in the PC pages the fixed keys mean one thing whatever is bound, and clicks are the menu's
        if (menu && (IsMenuKey(vk) || IsMouse(vk))) continue;
        if (IsDown(vk)) Press(pad, i), used = true;
    }
    if (menu) {
        constexpr std::pair<int, int> kFixed[] = {{VK_UP, Up},       {VK_DOWN, Down}, {VK_LEFT, Left},
                                                  {VK_RIGHT, Right}, {VK_RETURN, A},  {VK_BACK, B}};
        for (auto [vk, control] : kFixed)
            if (IsDown(vk)) Press(pad, control), used = true;
    }

    UpdateMouse();
    if (g_hold && !g_capture && Released()) g_hold = false;
    if (g_capture || g_hold) {
        g_look = Look{};
        pad = input::Pad{.connected = true};
        return used;
    }
    if (playing && !menu) {
        LookStick(pad.rx / 32767.0, pad.ry / 32767.0);
        if (pc::g_invert_x) g_look.x = -g_look.x;
        if (Inverted()) g_look.y = -g_look.y;
        bool node = layout == Layout::Node;
        if (!node) CameraSpeed(pad.rx, pc::g_camera_speed);  // left and right only: up and down is a position, not a speed
        if (Looking()) MouseLook(mouse[0], mouse[1]);
        else MouseStick(mouse[0], mouse[1], pad.rx, pad.ry);
        if (pc::g_invert_x) pad.rx = int16_t(std::clamp(-int(pad.rx), -32767, 32767));
        // the aim in a gun node has the game's Pitch Axis already
        if (node ? pc::g_invert_y.load() : InvertY()) pad.ry = int16_t(std::clamp(-int(pad.ry), -32767, 32767));
    } else {
        g_look = Look{};
    }
    Arrange(pad, layout);
    LogPad(pad);
    return used;
}

// ---- bindings

void GunForm() { g_gun_at = GetTickCount64(); }

Layout CurrentLayout() {
    if (!pc::g_modern_controls || !Playing()) return Layout::Plain;
    if (uint32_t state = kernel::R32(kDilation); state != kNoDilation) return Layout::Plain;
    uint32_t player = kernel::R32(kPlayer);
    if (!player) return Layout::Plain;
    if (kernel::R32(kPlayerState) == kInGunNode) return Layout::Node;
    return kernel::R32(player + 8) == kGunForm ? Layout::Gun : Layout::Form;
}

int ControlFor(int control, Layout layout) {
    if (layout == Layout::Plain) return control;
    switch (control) {
        case X: return layout == Layout::Form ? X : RTrig;  // the other forms' moves are told in A, B, X and Y
        case LTrig: return White;
        case RTrig: return Black;
        case White: return LTrig;
        case Black: return Right;
        default: return control;
    }
}

const char* Does(int control) {
    const bool modern = pc::g_modern_controls != 0;
    switch (control) {
        case Up: case Down: return "Looks at an enemy, or puts the camera behind you";
        case Left: case Right: return modern ? "Looks at an enemy. In the gun form it changes guns" : "Looks at an enemy, or puts the camera behind you";
        case Start: return "Pauses the game";
        case Back: return "Back in menus";
        case LThumb: return modern ? "The same as LT" : "The same as LB";
        case RThumb: return "Starts and leaves Time Dilation";
        case A: return "Jumps. In menus it selects";
        case B: return "An attack. In menus it goes back";
        case X: return "An attack. Fires in the gun form";
        case Y: return "An attack. Throws a grenade in the gun form";
        case Black: return modern ? "Morphs to the next form, in every form" : "Changes guns in the gun form";
        case White: return modern ? "Morphs to the last form, in every form" : "Blocks, turns invisible or absorbs bullets, by the form";
        case LTrig: return modern ? "Blocks, turns invisible or absorbs bullets, by the form" : "Morphs to the last form";
        case RTrig: return modern ? "The same as X, in every form" : "Morphs to the next form";
        default: return nullptr;
    }
}

Look TakeLook() {
    g_look_at = GetTickCount64();
    Look look = g_look;
    g_look.mouse_x = g_look.mouse_y = 0;
    return look;
}

int Key(int control) { return g_key[control]; }
int Source(int control) { return g_source[control]; }

int BindKey(int control, int key) {
    int was = g_key[control], other = -1;
    for (int i = 0; i < kCount; i++)
        if (i != control && g_key[i] == key) g_key[i] = was, other = i;
    g_key[control] = key;
    return other;
}

int BindPad(int control, int source) {
    int was = g_source[control], other = -1;
    for (int i = 0; i < kPadControls; i++)
        if (i != control && g_source[i] == source) g_source[i] = was, other = i;
    g_source[control] = source;
    return other;
}

void ResetKeys() {
    for (int i = 0; i < kCount; i++) g_key[i] = kControls[i].key;
}
void ResetPad() {
    for (int i = 0; i < kPadControls; i++) g_source[i] = i;
}

// unknown names and values of the wrong kind leave the default
void Load(const void* table) {
    const toml::table& t = *static_cast<const toml::table*>(table);
    ResetKeys();
    ResetPad();
    if (const toml::table* keys = t["keyboard"].as_table()) {
        for (int i = 0; i < kCount; i++) {
            auto name = (*keys)[kControls[i].name].value<std::string>();
            if (int vk = name ? KeyByName(*name) : 0; vk && Bindable(vk)) g_key[i] = vk;
        }
        // a file written by hand can have one key twice: every control then has its own again
        for (int i = 0; i < kCount; i++)
            for (int j = 0; j < i; j++)
                if (g_key[i] == g_key[j]) {
                    LOGE("settings: %s and %s had the same key, all keys are back at their defaults", kControls[j].name, kControls[i].name);
                    ResetKeys();
                    i = kCount;
                    break;
                }
    }
    if (const toml::table* pads = t["controller"].as_table()) {
        for (int i = 0; i < kPadControls; i++) {
            auto name = (*pads)[kControls[i].name].value<std::string>();
            for (int j = 0; name && j < kPadControls; j++)
                if (*name == kControls[j].name) g_source[i] = j;
        }
        uint32_t used = 0;
        for (const std::atomic<int>& source : g_source) used |= 1u << source;
        if (used != (1u << kPadControls) - 1) {
            LOGE("settings: two controls had the same button, all buttons are back at their defaults");
            ResetPad();
        }
    }
}

void Save(void* table) {
    toml::table& t = *static_cast<toml::table*>(table);
    toml::table keys, pads;
    for (int i = 0; i < kCount; i++) keys.insert_or_assign(kControls[i].name, StableName(g_key[i]));
    for (int i = 0; i < kPadControls; i++) pads.insert_or_assign(kControls[i].name, kControls[g_source[i]].name);
    t.insert_or_assign("keyboard", std::move(keys));
    t.insert_or_assign("controller", std::move(pads));
}

// ---- names

std::wstring NameOfKey(int vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::wstring(1, wchar_t(vk));
    if (vk >= VK_F1 && vk <= VK_F24) return L"F" + std::to_wstring(vk - VK_F1 + 1);
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return L"Num " + std::to_wstring(vk - VK_NUMPAD0);
    // a punctuation key as the layout labels it, when that is a character the fonts have
    if (vk >= VK_OEM_1) {
        UINT c = MapVirtualKeyW(UINT(vk), MAPVK_VK_TO_CHAR);
        if (c > ' ' && c < 127) return std::wstring(1, wchar_t(c));
    }
    for (const KeyInfo& k : kKeys)
        if (k.key == vk) return k.shown;
    wchar_t name[16];
    std::swprintf(name, std::size(name), L"Key %02X", vk & 0xFF);
    return name;
}

std::wstring KeyName(int control) { return NameOfKey(g_key[control]); }

bool PlayStation() {
    uint32_t chosen = pc::g_button_pictures;
    return chosen ? chosen == 2 : input::PlayStationController();
}

std::wstring PadName(int c) {
    constexpr const wchar_t* kPlayStation[] = {L"Options", L"Create", L"L3", L"R3", L"Cross", L"Circle", L"Square",
                                               L"Triangle", L"R1", L"L1", L"L2", L"R2"};
    if (c < 0 || c >= kPadControls) return L"?";
    if (c >= Start && PlayStation()) return kPlayStation[c - Start];
    std::string label = kControls[c].label;
    return std::wstring(label.begin(), label.end());
}

std::wstring ControlName(int c) {
    if (c < kPadControls) return PadName(c);
    std::string label = kControls[c].label;
    return std::wstring(label.begin(), label.end());
}

bool IsMenuKey(int vk) {
    return vk == VK_UP || vk == VK_DOWN || vk == VK_LEFT || vk == VK_RIGHT || vk == VK_RETURN || vk == VK_ESCAPE ||
           vk == VK_BACK;
}

// ---- reading a new binding

void Menu(bool open) {
    if (g_menu.exchange(open) != open) g_hold = true;
    if (open) ReleaseMouse();
}

void Capture(bool on) {
    g_capture = on;
    if (!on) return;
    for (int vk = 1; vk < 0xFF; vk++) g_key_was[vk] = IsDown(vk);
    g_pad_was = PadMask(g_raw);
}

void Hold() { g_hold = true; }

bool Released() {
    if (PadMask(g_raw)) return false;
    for (int vk = 1; vk < 0xFF; vk++)
        if ((Bindable(vk) || vk == VK_ESCAPE) && IsDown(vk)) return false;
    return true;
}

int NewKey() {
    int found = 0;
    for (int vk = 1; vk < 0xFF; vk++) {
        bool down = (Bindable(vk) || vk == VK_ESCAPE) && IsDown(vk);
        if (down && !g_key_was[vk] && !found) found = vk;
        g_key_was[vk] = down;
    }
    return found;
}

int NewPad() {
    uint32_t mask = PadMask(g_raw), fresh = mask & ~g_pad_was;
    g_pad_was = mask;
    for (int i = 0; i < kPadControls; i++)
        if (fresh >> i & 1) return i;
    return -1;
}

bool StickMoved() {
    for (int16_t a : {g_raw.lx, g_raw.ly, g_raw.rx, g_raw.ry})
        if (std::abs(int(a)) > 20000) return true;
    return false;
}

bool KeyDown(int vk) { return (Bindable(vk) || vk == VK_ESCAPE) && IsDown(vk); }
bool PadDown(int source) { return PadMask(g_raw) >> source & 1; }

// ---- window thread

void Window(void* hwnd) {
    RAWINPUTDEVICE mouse{1, 2, 0, static_cast<HWND>(hwnd)};
    if (!RegisterRawInputDevices(&mouse, 1, sizeof(mouse))) LOGE("mouse camera: raw input failed (%lu)", GetLastError());
}

bool Message(void*, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t* result) {
    if (msg == WM_KILLFOCUS || (msg == WM_ACTIVATE && LOWORD(wp) == WA_INACTIVE)) ReleaseMouse();
    if (msg == WM_INPUT && g_mouse_on) {
        RAWINPUT in{};
        UINT size = sizeof(in);
        if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, &in, &size, sizeof(RAWINPUTHEADER)) != UINT(-1) &&
            in.header.dwType == RIM_TYPEMOUSE && !(in.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {
            g_dx += in.data.mouse.lLastX;
            g_dy += in.data.mouse.lLastY;
        }
    }
    if (msg == WM_SETCURSOR && g_mouse_on && LOWORD(lp) == HTCLIENT) {
        SetCursor(nullptr);
        *result = 1;
        return true;
    }
    // Alt may be a key of the game's: it must not open the window menu and stall the game
    if (msg == WM_SYSCOMMAND && (wp & 0xFFF0) == SC_KEYMENU) {
        *result = 0;
        return true;
    }
    return false;
}

}  // namespace keyboard
