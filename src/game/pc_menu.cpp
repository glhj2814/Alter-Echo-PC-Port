// The PC Settings pages: page stack, drawing and input, and the hooks that put them in the title's Options (state 0x10)
// and the pause menu (state 0x15). docs/options_menu.md describes the game's side. Everything but the mouse runs on the
// game's main thread.
#include "game/pc_menu.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <initializer_list>
#include <mutex>
#include <vector>

#include "app/app.h"
#include "app/panel.h"
#include "common/keyboard.h"
#include "common/options.h"
#include "core/log.h"
#include "game/button_pictures.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

using kernel::R32;
using kernel::W32;

namespace pcmenu {
namespace {

using Clock = std::chrono::steady_clock;
double Now() { return std::chrono::duration<double>(Clock::now().time_since_epoch()).count(); }

// ---- the game's functions and data

constexpr uint32_t kStates = 0x1E7BD0, kPad = 0x1E94C4, kPadThere = 0x1E7BE4, kRenderer = 0x265360;
constexpr uint32_t kMenuFont = 0x46BD5C, kHintFont = 0x46BD58, kTextDrawer = 0x46A858, kVibration = 0x1E87F8;
constexpr uint32_t kSoundMove = 0x42, kSoundConfirm = 0x43;
constexpr uint32_t kMainMenu = 0x0C, kTitle = 0x10, kPause = 0x15;
constexpr uint32_t kItem = 0x40, kExitItem = 0x41;  // our rows in the game's lists

uint32_t F(float v) {
    uint32_t u;
    std::memcpy(&u, &v, 4);
    return u;
}
uint8_t R8(uint32_t va) { return *static_cast<uint8_t*>(kernel::HostPtr(va)); }

using Args = std::initializer_list<uint32_t>;
uint32_t Call(X86Context& ctx, uint32_t fn, Args args = {}) { return kernel::CallGuest(ctx, fn, args); }
uint32_t CallThis(X86Context& ctx, uint32_t self, uint32_t fn, Args args = {}) {
    uint32_t ecx = ctx.ecx;
    ctx.ecx = self;
    uint32_t r = kernel::CallGuest(ctx, fn, args);
    ctx.ecx = ecx;
    return r;
}
uint32_t CallRenderer(X86Context& ctx, uint32_t method, Args args) {
    uint32_t r = R32(kRenderer);
    return CallThis(ctx, r, R32(R32(r) + method), args);
}
// the recompiled body of an overridden function without arguments
void Original(X86Context& ctx, uint8_t* base, X86Func* fn) {
    ctx.esp -= 4;
    W32(ctx.esp, 0xFFFFFFF0u);
    fn(ctx, base);
}
uint32_t Block(X86Context& ctx, uint32_t state) { return CallThis(ctx, R32(kStates), 0x17420, {state}); }
void Sound(X86Context& ctx, uint32_t n) {
    Call(ctx, 0x70CD0, {Call(ctx, 0x6D590, {n}), F(1.0f), 0, 0, 0});
}

// guest stack for one drawing call
struct Scratch {
    X86Context& ctx;
    uint32_t esp, va;
    Scratch(X86Context& c, uint32_t size) : ctx(c), esp(c.esp) {
        ctx.esp = (ctx.esp - size) & ~15u;
        va = ctx.esp;
    }
    ~Scratch() { ctx.esp = esp; }
};

struct Colour {
    float v[4];
};
constexpr Colour kIdle{1.0f, 0.5f, 0.5f, 0.5f}, kBright{1.0f, 0.8f, 1.0f, 1.0f}, kBlink{1.0f, 1.0f, 1.0f, 0.5f};
constexpr Colour kDim{0.5f, 0.5f, 0.52f, 0.8f}, kDimBright{0.72f, 0.72f, 0.76f, 0.9f}, kWhite{1.0f, 1.0f, 1.0f, 1.0f};

Colour Blend(X86Context& ctx, const Colour& a, const Colour& b) {
    Scratch s(ctx, 48);
    std::memcpy(kernel::HostPtr(s.va), &a, 16);
    std::memcpy(kernel::HostPtr(s.va + 16), &b, 16);
    Call(ctx, 0xB64A0, {s.va, s.va + 16, s.va + 32});
    Colour out;
    std::memcpy(&out, kernel::HostPtr(s.va + 32), 16);
    return out;
}
Colour RowColour(X86Context& ctx, bool selected, bool dim, float fade) {
    Colour c = !selected ? (dim ? kDim : kIdle) : dim ? Blend(ctx, kDimBright, kDim) : Blend(ctx, kBright, kBlink);
    c.v[3] *= fade;
    return c;
}

struct Style {
    uint32_t font = kMenuFont;
    float size = 0.5f;
    bool centred = false, from_top = false;  // y is its middle, or its top
    float wrap_w = 0, wrap_h = 0;
};
void Write(X86Context& ctx, std::wstring text, float x, float y, const Colour& c, const Style& style = {}) {
    if (text.size() > 290) text.resize(290);
    Scratch s(ctx, 0x880 + 16 + 600);
    uint32_t t = s.va, colour = t + 0x880, chars = colour + 16;
    std::memcpy(kernel::HostPtr(colour), &c, 16);
    std::memcpy(kernel::HostPtr(chars), text.c_str(), (text.size() + 1) * 2);
    CallThis(ctx, t, 0xE47E0);
    CallThis(ctx, t, 0xE3430, {R32(style.font)});
    CallThis(ctx, t, 0xE35F0, {style.centred, !style.from_top});
    CallThis(ctx, t, 0xE35A0, {1});
    CallThis(ctx, t, 0xE3470, {F(x), F(y)});
    if (style.wrap_w > 0) CallThis(ctx, t, 0xE34F0, {F(style.wrap_w), F(style.wrap_h)});
    CallThis(ctx, t, 0xE5030, {F(style.size)});
    CallThis(ctx, t, 0xE4E90, {colour, colour, colour, colour});
    g_own_text = true;
    CallThis(ctx, t, 0xE30B0, {chars});
    g_own_text = false;
    CallThis(ctx, kTextDrawer, 0xE5F20, {t});
}
std::wstring Wide(const std::string& s) { return std::wstring(s.begin(), s.end()); }
std::string Narrow(const std::wstring& s) {  // plain ASCII
    std::string out;
    for (wchar_t c : s) out += char(c);
    return out;
}

// the slider pictures the menu's state block holds while it is up
constexpr float kBarLeft = 0.58f, kBarWidth = 0.38f;
void DrawSlider(X86Context& ctx, uint32_t block, uint32_t state, float y, float value, const Colour& c) {
    uint32_t bar = block + (state == kTitle ? 0x50 : 0x68), knob = bar + 12;
    Scratch s(ctx, 64);
    for (int i = 0; i < 4; i++) std::memcpy(kernel::HostPtr(s.va + i * 16), &c, 16);
    CallRenderer(ctx, 0xB4, {5});
    CallRenderer(ctx, 0xBC, {3, 0});
    auto picture = [&](uint32_t p, float x0, float x1) {
        float h = GF(p + 8) * 0.5f;
        CallRenderer(ctx, 0x110, {R32(p), F(x0), F(x1), F(y - h), F(y + h), 0, 0, F(1), F(1), s.va, 0});
    };
    picture(bar, kBarLeft, kBarLeft + kBarWidth);
    float x = kBarLeft + kBarWidth * std::clamp(value, 0.0f, 1.0f), w = GF(knob + 4) * 0.5f;
    picture(knob, x - w, x + w);
}

// ---- mouse, from the window thread

struct Mouse {
    int x = 0, y = 0, wheel = 0, left = 0, right = 0;
    bool down = false, moved = false, back = false;
};
std::mutex g_mouse_lock;
Mouse g_mouse;
std::atomic<double> g_taken{0};  // the last time a menu read it
std::atomic<Device> g_device{Device::Pad};
std::atomic<bool> g_page_open{false};

void SetPageOpen(bool open) {
    g_page_open = open;
    keyboard::Menu(open);
}

struct Pointer : Mouse {
    float u = -1, v = -1;  // the game's 0 to 1 coordinates
};
bool MenuUp() { return Now() - g_taken < 0.5; }

Pointer TakeMouse() {
    Pointer p;
    {
        std::lock_guard lock(g_mouse_lock);
        static_cast<Mouse&>(p) = g_mouse;
        g_mouse.wheel = g_mouse.left = g_mouse.right = 0;
        g_mouse.moved = g_mouse.back = false;
    }
    if (!MenuUp()) p.wheel = p.left = p.right = 0, p.moved = p.back = false;  // from before the menu
    g_taken = Now();
    RECT r{};
    GetClientRect(static_cast<HWND>(app::Window()), &r);
    if (r.right <= 0 || r.bottom <= 0) return p;
    // where the renderers put the frame, then the game's safe area in it
    float w = float(r.right), h = float(r.bottom), aspect = pc::MenuAspect();
    float vw = std::min(w, h * aspect), vh = vw / aspect;
    p.u = ((p.x + 0.5f - (w - vw) / 2) / vw * 640 - 30) / 579;
    p.v = ((p.y + 0.5f - (h - vh) / 2) / vh * 480 - 16) / 447;
    return p;
}

// ---- pages

constexpr float kTitleY = 0.12f, kFirstY = 0.25f, kStepY = 0.065f, kHelpY = 0.845f, kHintY = 0.90f;
constexpr int kShown = 8;
constexpr float kLabelX = 0.10f, kValueX = 0.54f, kOnX = 0.64f, kOffX = 0.74f;
constexpr float kNoX = 0.58333f, kYesX = 0.41667f, kAnswerY = 0.6f;

struct Level {
    const Page* page;
    int selected = 0, top = 0;
    double opened = 0;
};
std::vector<Level> g_stack;

struct Question {
    const char* text = nullptr;
    void (*yes)() = nullptr;
    void (*no)() = nullptr;
    double until = 0;
    bool answer = false;
} g_question;

// a binding being read
struct Reading {
    bool active = false, armed = false, pad = false;
    int control = 0;
    double until = 0;
} g_reading;
constexpr int kReadSeconds = 6;
std::string g_note;  // what the last binding did, on the help line until the selection moves
int g_note_row = -1;

void StopReading() {
    if (!g_reading.active) return;
    g_reading = {};
    keyboard::Capture(false);
    keyboard::Hold();
}

bool g_wait_release = false;  // a button that closed or opened a page is still down
bool g_title_row = false;     // the title's seventh row is selected
bool g_dragging = false;

bool Enabled(const Row& r) { return !r.enabled || r.enabled(); }

void Select(Level& l, int i) {
    l.selected = i;
    l.top = std::clamp(l.top, i - kShown + 1, i);
    l.top = std::clamp(l.top, 0, std::max(0, int(l.page->rows.size()) - kShown));
    // the heading over the top row stays with it
    if (i && l.top == i && l.page->rows[size_t(i - 1)].kind == Kind::Header) l.top = i - 1;
}

void Answer(bool yes) {
    Question q = g_question;
    g_question = {};
    if (void (*f)() = yes ? q.yes : q.no) f();
}

// an unanswered question counts as No
void CloseAll() {
    if (g_question.text) Answer(false);
    StopReading();
    g_note_row = -1;
    while (!g_stack.empty()) {
        void (*closed)() = g_stack.back().page->closed;
        g_stack.pop_back();
        if (closed) closed();
    }
    g_dragging = false;
    SetPageOpen(false);
}

void Back() {
    void (*closed)() = g_stack.back().page->closed;
    g_stack.pop_back();
    if (closed) closed();
    g_note_row = -1;
    if (g_stack.empty()) SetPageOpen(false);
    else g_stack.back().opened = Now();
    g_dragging = false;
    g_wait_release = true;
}

bool Pressed(X86Context& ctx, uint32_t action) { return CallThis(ctx, R32(kPad), 0x2D4C0, {action}) & 0xFF; }
bool Held(X86Context& ctx, uint32_t action) { return CallThis(ctx, R32(kPad), 0x2D450, {action}) & 0xFF; }

// true while the button that opened or closed a page has not been let go: the game must not see it as a new press
bool WaitRelease(X86Context& ctx) {
    if (!g_wait_release) return false;
    for (uint32_t action : {4u, 7u, 0xCu, 0xDu})
        if (Held(ctx, action)) return true;
    g_wait_release = false;
    return false;
}

void DrawQuestion(X86Context& ctx, float fade) {
    const Question& q = g_question;
    int left = std::max(0, int(std::ceil(q.until - Now())));
    char text[200];
    std::snprintf(text, sizeof(text), q.text, left);
    CallRenderer(ctx, 0x12C, {0xFFFFFFFFu, F(0.25f), F(0.35f), F(0.75f), F(0.65f), 0, 0, 0, F(fade), 0, 0, 0, 0, 0, 0});
    Colour c = kWhite;
    c.v[3] = fade;
    Write(ctx, Wide(text), 0.25f, 0.35f, c, {.centred = true, .wrap_w = 0.5f, .wrap_h = 0.2f});
    auto answer = [&](const wchar_t* word, float x, bool on) {
        Write(ctx, word, x, kAnswerY, RowColour(ctx, on, false, fade), {.size = on ? 0.55f : 0.5f, .centred = true});
    };
    answer(L"No", kNoX, !q.answer);
    answer(L"Yes", kYesX, q.answer);
}

void DrawReading(X86Context& ctx, float fade) {
    int left = std::max(0, int(std::ceil(g_reading.until - Now())));
    char text[200];
    std::snprintf(text, sizeof(text), g_reading.pad ? "Press a button for %s: %d. Move a stick to cancel"
                                                    : "Press a key for %s: %d. ~ to cancel",
                  Narrow(keyboard::ControlName(g_reading.control)).c_str(), left);
    std::wstring shown = Wide(text);
    if (size_t esc = shown.find(L'~'); esc != std::wstring::npos)
        shown.replace(esc, 1, buttons::Ready() ? std::wstring(1, buttons::KeyChar(VK_ESCAPE)) : L"Esc");
    CallRenderer(ctx, 0x12C, {0xFFFFFFFFu, F(0.2f), F(0.32f), F(0.8f), F(0.68f), 0, 0, 0, F(fade), 0, 0, 0, 0, 0, 0});
    Colour c = kWhite;
    c.v[3] = fade;
    Write(ctx, shown, 0.2f, 0.34f, c, {.centred = true, .wrap_w = 0.6f, .wrap_h = 0.32f});
}

void DrawRow(X86Context& ctx, uint32_t block, uint32_t state, const Row& r, float y, bool selected, float fade) {
    if (r.kind == Kind::Header) {
        Colour c = kWhite;
        c.v[3] = fade;
        Write(ctx, Wide(r.label), kLabelX, y, c, {.size = 0.45f});
        return;
    }
    bool dim = !Enabled(r);
    float size = selected ? 0.55f : 0.5f;
    Colour c = RowColour(ctx, selected, dim, fade), off = dim ? kDim : kIdle;
    off.v[3] *= fade;
    Write(ctx, r.kind == Kind::Bind ? keyboard::ControlName(r.control) : Wide(r.label), kLabelX, y, c, {.size = size});
    if (r.kind == Kind::Choice) Write(ctx, Wide(r.value()), kValueX, y, c, {.size = size});
    if (r.kind == Kind::Slider) DrawSlider(ctx, block, state, y, r.get(), c);
    // the menu font lacks most punctuation, the bold hint font has it all
    if (r.kind == Kind::Bind) {
        int key = keyboard::Key(r.control), source = keyboard::Source(r.control);
        std::wstring name = r.pad ? keyboard::PadName(source) : keyboard::NameOfKey(key);
        if (buttons::Ready()) name = std::wstring(1, r.pad ? buttons::PadChar(source) : buttons::KeyChar(key)) + L"  " + name;
        // small letters: lighter than the label's colour, to stay readable over the title's picture
        Colour value = selected ? c : Colour{1.0f, 0.85f, 0.8f, 0.8f * fade};
        Write(ctx, name, kValueX, y, value, {.font = kHintFont, .size = selected ? 1.3f : 1.15f});
    }
    if (r.kind == Kind::Toggle) {
        bool on = r.on();
        Colour chosen = dim ? kDimBright : selected ? c : kBright;
        if (!dim && !selected) chosen.v[3] *= fade;
        Write(ctx, L"On", kOnX, y, on ? chosen : off, {.size = on ? size : 0.5f});
        Write(ctx, L"Off", kOffX, y, on ? off : chosen, {.size = on ? 0.5f : size});
    }
}

std::wstring Hints(const Row& r) {
    Device d = g_device;
    bool question = g_question.text, value = !question && r.kind != Kind::Action;
    std::wstring select = value ? L"Change" : L"Select";
    if (!question && r.verb) select = Wide(r.verb());
    if (!question && !Enabled(r)) select.clear();
    std::wstring back = question ? L"No" : L"Back";
    std::wstring a = L"\u00B2", b = L"\u00AF";
    // the bound key where it works here, else the key that always does
    int ka = keyboard::Key(keyboard::A), kb = keyboard::Key(keyboard::B);
    auto fixed = [](int k) { return k <= VK_XBUTTON2 || keyboard::IsMenuKey(k); };
    if (fixed(ka) || ka == kb) ka = VK_RETURN;
    if (fixed(kb)) kb = VK_ESCAPE;
    if (d == Device::Mouse) ka = VK_LBUTTON, kb = VK_RBUTTON;
    if (buttons::Ready()) {
        // the menu's own buttons, whatever the game's are bound to
        a = d == Device::Pad ? buttons::PadChar(keyboard::A) : buttons::KeyChar(ka);
        b = d == Device::Pad ? buttons::PadChar(keyboard::B) : buttons::KeyChar(kb);
    } else if (d != Device::Pad) {
        a = L"[" + keyboard::NameOfKey(ka) + L"]";
        b = L"[" + keyboard::NameOfKey(kb) + L"]";
    }
    return (select.empty() ? L"" : a + L" " + select + L"     ") + b + L" " + back;
}

void DrawPage(X86Context& ctx, uint32_t state, float fade) {
    Level& l = g_stack.back();
    uint32_t block = Block(ctx, state);
    float t = std::clamp(float(Now() - l.opened) * 5, 0.0f, 1.0f);
    fade *= t * t;
    Colour white = kWhite;
    white.v[3] = fade;
    Write(ctx, Wide(l.page->title), 0.5f, kTitleY, white, {.size = 1.0f, .centred = true});
    int count = int(l.page->rows.size()), end = std::min(count, l.top + kShown);
    // the game's box hides what is behind it only in the middle, so the rows step back
    float rows = g_question.text || g_reading.active ? fade * 0.35f : fade;
    for (int i = l.top; i < end; i++)
        DrawRow(ctx, block, state, l.page->rows[size_t(i)], kFirstY + kStepY * float(i - l.top), i == l.selected, rows);
    Colour more = kIdle;
    more.v[3] = rows;
    if (l.top > 0) Write(ctx, L"More...", 0.5f, kFirstY - 0.052f, more, {.size = 0.4f, .centred = true});
    if (end < count) Write(ctx, L"More...", 0.5f, kFirstY + kStepY * kShown - 0.01f, more, {.size = 0.4f, .centred = true});
    const Row& r = l.page->rows[size_t(l.selected)];
    Style hint{.font = kHintFont, .size = 1.0f, .centred = true};
    if (!g_question.text && !g_reading.active) {
        std::string help;
        if (l.selected == g_note_row) help = g_note;
        else if (r.help) help = r.help();
        else if (const char* does = r.kind == Kind::Bind ? keyboard::Does(r.control) : nullptr)
            help = does;
        else if (r.kind == Kind::Bind)
            help = r.pad ? "Choose it, then press a button or trigger" : "Choose it, then press a key or mouse button";
        if (!help.empty()) Write(ctx, Wide(help), 0.5f, kHelpY, white, hint);
        Write(ctx, Hints(r), 0.5f, kHintY, white, hint);
    }
    if (g_question.text) DrawQuestion(ctx, fade);
    if (g_reading.active) DrawReading(ctx, fade);
}

void QuestionInput(X86Context& ctx, const Pointer& m, bool confirm, bool back, bool side) {
    auto over = [&](float x) { return std::abs(m.u - x) < 0.07f && std::abs(m.v - kAnswerY) < 0.035f; };
    bool no = over(kNoX), yes = over(kYesX);
    if (m.moved && (no || yes) && g_question.answer != yes) g_question.answer = yes, Sound(ctx, kSoundMove);
    if (side) g_question.answer = !g_question.answer, Sound(ctx, kSoundMove);
    if (back || confirm || (m.left && (no || yes))) {
        bool answer = !back && (confirm ? g_question.answer : yes);
        Sound(ctx, kSoundConfirm);
        g_wait_release = true;
        Answer(answer);
    }
}

void StartReading(const Row& r) {
    g_reading = {true, false, r.pad, r.control, Now() + kReadSeconds};
    g_note_row = -1;
    keyboard::Capture(true);
}

// a binding swaps with whatever had the key or button, so every control keeps one
void Bound(X86Context& ctx, int other, const std::wstring& old) {
    g_note_row = -1;
    if (other >= 0) {
        std::wstring note = L"Swapped: " + keyboard::ControlName(other) + L" now has " + old;
        g_note.assign(note.begin(), note.end());
        g_note_row = g_stack.back().selected;
    }
    Sound(ctx, kSoundConfirm);
    app::Save();
    StopReading();
}

// Esc and a timeout cancel either kind; so does the controller's B for a key, and a stick or right click for a button
void ReadingInput(X86Context& ctx, const Pointer& m) {
    int key = keyboard::NewKey(), button = keyboard::NewPad();
    bool cancel = m.back || key == VK_ESCAPE || Now() >= g_reading.until;
    if (g_reading.armed)
        cancel |= g_reading.pad ? m.right != 0 || keyboard::StickMoved() : button == keyboard::B;
    if (cancel) {
        Sound(ctx, kSoundConfirm);
        StopReading();
        return;
    }
    // what started the reading has to be let go first
    if (!g_reading.armed) {
        g_reading.armed = keyboard::Released();
        return;
    }
    int c = g_reading.control;
    if (!g_reading.pad && key) {
        std::wstring old = keyboard::KeyName(c);
        Bound(ctx, keyboard::BindKey(c, key), old);
    } else if (g_reading.pad && button >= 0) {
        std::wstring old = keyboard::PadName(keyboard::Source(c));
        Bound(ctx, keyboard::BindPad(c, button), old);
    }
}

void PageInput(X86Context& ctx) {
    Pointer m = TakeMouse();
    uint32_t pad = R32(kPad);
    bool back = CallThis(ctx, pad, 0x2DDA0) & 0xFF, confirm = CallThis(ctx, pad, 0x2DD00) & 0xFF;
    bool up = R8(pad + 0x2C4), down = R8(pad + 0x2C5);
    int side = int(R8(pad + 0x2C7) != 0) - int(R8(pad + 0x2C6) != 0);
    if (g_reading.active) {
        ReadingInput(ctx, m);
        return;
    }
    back |= m.back || m.right;
    if (g_question.text) {
        QuestionInput(ctx, m, confirm, back, side != 0);
        return;
    }
    if (back) {
        Sound(ctx, kSoundConfirm);
        Back();
        return;
    }
    Level& l = g_stack.back();
    std::span<const Row> rows = l.page->rows;
    int count = int(rows.size());

    if (up != down) {
        int i = l.selected;
        do i = app::panel::Wrap(i, up ? -1 : 1, count);
        while (rows[size_t(i)].kind == Kind::Header);
        Select(l, i);
        g_note_row = -1;
        g_dragging = false;
        Sound(ctx, kSoundMove);
    }
    if (m.wheel && count > kShown) {
        l.top = std::clamp(l.top - m.wheel, 0, count - kShown);
        int i = std::clamp(l.selected, l.top, l.top + kShown - 1);
        if (rows[size_t(i)].kind == Kind::Header) i++;
        if (i != l.selected) l.selected = i, Sound(ctx, kSoundMove);
    }
    int hover = -1;
    if (m.u >= 0.05f && m.u <= 1.0f) {
        int i = int(std::floor((m.v - kFirstY) / kStepY + 0.5f));
        if (i >= 0 && i < kShown && l.top + i < count && rows[size_t(l.top + i)].kind != Kind::Header) hover = l.top + i;
    }
    if (m.moved && !g_dragging && hover >= 0 && hover != l.selected) {
        Select(l, hover);
        Sound(ctx, kSoundMove);
    }

    const Row& r = rows[size_t(l.selected)];
    if (!m.down && !m.left) g_dragging = false;
    if (!Enabled(r)) return;
    if (m.left && hover == l.selected) {
        if (r.kind == Kind::Slider) g_dragging = m.u > kBarLeft - 0.03f;
        else if (r.kind == Kind::Action || r.kind == Kind::Bind) confirm = true;
        else if (r.kind == Kind::Toggle) {
            // on a word, that word; elsewhere the other one
            bool on = r.on(), off_word = m.u >= kOffX - 0.02f, on_word = !off_word && m.u >= kOnX - 0.02f;
            if (off_word ? on : on_word ? !on : true) side = 1;
        } else side = 1;
    }
    if (g_dragging) {
        r.set(std::clamp((m.u - kBarLeft) / kBarWidth, 0.0f, 1.0f));
        if (!m.down) g_dragging = false;
        return;
    }
    if (r.kind == Kind::Bind) {
        if (!confirm) return;
        Sound(ctx, kSoundConfirm);
        StartReading(r);
        return;
    }
    if (side && r.kind != Kind::Action) {
        r.step(side);
        if (r.kind != Kind::Slider) Sound(ctx, kSoundConfirm);
    } else if (confirm) {
        if (r.kind == Kind::Slider && !r.confirm) return;
        Sound(ctx, kSoundConfirm);
        g_wait_release = true;
        if (r.confirm) r.confirm();
        else r.step(r.kind == Kind::Action ? 0 : 1);
    }
}

void OpenFrom(X86Context& ctx) {
    Sound(ctx, kSoundConfirm);
    g_wait_release = true;
    Open(kMain);
}

// Quit to Desktop's question, over a menu of the game's with no page open
bool Leaving() { return g_question.text && g_stack.empty(); }

void AskExit(X86Context& ctx, const char* text) {
    Sound(ctx, kSoundConfirm);
    g_wait_release = true;
    SetPageOpen(true);
    // as the window's close button does
    Ask(text, [] { PostMessageW(static_cast<HWND>(app::Window()), WM_CLOSE, 0, 0); }, nullptr);
}

void LeavingInput(X86Context& ctx) {
    Pointer m = TakeMouse();
    uint32_t pad = R32(kPad);
    bool back = CallThis(ctx, pad, 0x2DDA0) & 0xFF, confirm = CallThis(ctx, pad, 0x2DD00) & 0xFF;
    QuestionInput(ctx, m, confirm, back || m.back || m.right, (R8(pad + 0x2C6) != 0) != (R8(pad + 0x2C7) != 0));
    if (!g_question.text) SetPageOpen(false);
}

// a click on our row in the game's own list
bool RowClicked(const Pointer& m, float y) {
    return m.left && m.u > 0.05f && m.u < 0.5f && std::abs(m.v - y) < 0.028f;
}

// a countdown runs out even while the controller is missing and no input is read
void Tick() {
    if (g_question.text && g_question.until > 0 && Now() >= g_question.until) Answer(false);
    if (g_reading.active && Now() >= g_reading.until) StopReading();
}

// ---- title Options

constexpr int kTitleRows = 6;
float TitleY(int row) { return 0.36f + 0.06f * float(row); }

void TitleDraw(X86Context& ctx, uint8_t* base, X86Func* original) {
    Tick();
    uint32_t block = Block(ctx, kTitle);
    float f = std::clamp(GF(Block(ctx, 0) + 4) * 5, 0.0f, 1.0f), fade = f * f;
    if (!R8(kPadThere)) {
        Original(ctx, base, original);
        return;
    }
    if (!g_stack.empty()) {
        DrawPage(ctx, kTitle, fade);
        return;
    }
    // the original with no rows: its title and hints. "Select" shows for row 0 only
    uint32_t selected = R32(block), count = R32(block + 4);
    W32(block + 4, 0);
    if (g_title_row) W32(block, 0);
    Original(ctx, base, original);
    W32(block, selected);
    W32(block + 4, count);
    constexpr uint32_t kDraw[kTitleRows] = {0xB2CF0, 0xB2E40, 0xB3130, 0xB3420, 0xB3710, 0xB39F0};
    for (uint32_t i = 0; i < std::min(count, uint32_t(kTitleRows)); i++) {
        uint32_t item = R32(block + 8 + i * 4);
        if (item < kTitleRows) Call(ctx, kDraw[item], {F(TitleY(int(i))), F(fade), !g_title_row && i == selected});
    }
    Write(ctx, L"PC Settings", kLabelX, TitleY(kTitleRows), RowColour(ctx, g_title_row, false, fade),
          {.size = g_title_row ? 0.55f : 0.5f});
}

// what the game does when the selection leaves a row: previews stop, the effects volume comes back
void TitleLeaveRow(X86Context& ctx, uint32_t block) {
    Call(ctx, 0xB2910);
    Call(ctx, 0x6D480, {R32(block + 0x34)});
    if (uint32_t v = CallThis(ctx, kVibration, 0x22BA0, {R32(block + 0x30)})) W32(v + 8, 0);
}

void TitleInput(X86Context& ctx, uint8_t* base, X86Func* original) {
    if (!R8(kPadThere)) return;
    if (!g_stack.empty()) {
        PageInput(ctx);
        return;
    }
    bool clicked = RowClicked(TakeMouse(), TitleY(kTitleRows));
    if (WaitRelease(ctx)) return;
    uint32_t block = Block(ctx, kTitle), pad = R32(kPad), last = R32(block + 4) - 1;
    bool a = Pressed(ctx, 7), leave = (CallThis(ctx, pad, 0x2DDA0) & 0xFF) || Pressed(ctx, 0xC);
    bool up = R8(pad + 0x2C4), down = R8(pad + 0x2C5);
    if (!leave && (clicked || (g_title_row && a))) {
        if (!g_title_row) TitleLeaveRow(ctx, block);
        g_title_row = true;
        OpenFrom(ctx);
        return;
    }
    if (leave || (a && !g_title_row)) {
        Original(ctx, base, original);
        return;
    }
    if (g_title_row) {
        if (up == down) return;
        g_title_row = false;
        W32(block, up ? last : 0);
        Sound(ctx, kSoundMove);
        return;
    }
    uint32_t selected = R32(block);
    if (up != down && selected == (up ? 0 : last)) {
        TitleLeaveRow(ctx, block);
        g_title_row = true;
        Sound(ctx, kSoundMove);
        return;
    }
    Original(ctx, base, original);
}

// ---- pause menu

constexpr uint32_t kPauseSlots = 13, kQuitItem = 8;

uint32_t FindItem(uint32_t block, uint32_t item) {
    uint32_t count = std::min(R32(block + 4), kPauseSlots), i = 0;
    while (i < count && R32(block + 8 + i * 4) != item) i++;
    return i;
}

// PC Settings goes before the game's Quit, Quit to Desktop after it
void InsertItem(uint32_t block, uint32_t item) {
    uint32_t count = R32(block + 4);
    if (count >= kPauseSlots || FindItem(block, item) < count) return;
    uint32_t at = std::min(FindItem(block, kQuitItem) + (item == kExitItem ? 1 : 0), count);
    for (uint32_t i = count; i > at; i--) W32(block + 8 + i * 4, R32(block + 4 + i * 4));
    W32(block + 8 + at * 4, item);
    W32(block + 4, count + 1);
}

void RemoveItem(uint32_t block, uint32_t item) {
    uint32_t count = R32(block + 4), at = FindItem(block, item);
    if (count > kPauseSlots || at >= count) return;
    for (uint32_t i = at; i + 1 < count; i++) W32(block + 8 + i * 4, R32(block + 12 + i * 4));
    W32(block + 4, count - 1);
}

// the game's own spacing while its rows stay clear of the hints
float PauseY(uint32_t row, uint32_t count) {
    return 0.25f + float(row) * std::min(0.065f, count > 1 ? 0.525f / float(count - 1) : 1.0f);
}

void PauseDraw(X86Context& ctx, uint8_t* base, X86Func* original) {
    Tick();
    uint32_t block = Block(ctx, kPause);
    if (!R8(kPadThere) || R32(block + 0x64)) {
        Original(ctx, base, original);
        return;
    }
    if (!g_stack.empty()) {
        DrawPage(ctx, kPause, 1.0f);
        return;
    }
    // the original with no rows: its title and hints, which go by the row's number; 8 is one with "Select"
    uint32_t selected = R32(block), count = R32(block + 4);
    W32(block + 4, 0);
    if (selected == FindItem(block, kItem) || selected == FindItem(block, kExitItem)) W32(block, 8);
    Original(ctx, base, original);
    W32(block, selected);
    W32(block + 4, count);
    if (Leaving()) {
        DrawQuestion(ctx, 1.0f);
        return;
    }
    constexpr uint32_t kDraw[] = {0x1A790, 0x1A8E0, 0x1ABD0, 0x1AEC0, 0x1B1B0, 0x1B480, 0x1B750,
                                  0x1B8A0, 0x1B9F0, 0x1BC90, 0x1BB40, 0x1BDE0, 0x1BF30};
    for (uint32_t i = 0; i < std::min(count, kPauseSlots); i++) {
        uint32_t item = R32(block + 8 + i * 4);
        float y = PauseY(i, count);
        bool on = i == selected;
        if (item < std::size(kDraw)) Call(ctx, kDraw[item], {F(y), on});
        if (item == kItem || item == kExitItem)
            Write(ctx, item == kItem ? L"PC Settings" : L"Quit to Desktop", kLabelX, y, RowColour(ctx, on, false, 1.0f),
                  {.size = on ? 0.55f : 0.5f});
    }
}

void PauseInput(X86Context& ctx, uint8_t* base, X86Func* original) {
    if (!R8(kPadThere)) return;
    if (!g_stack.empty()) {
        PageInput(ctx);
        return;
    }
    if (Leaving()) {
        LeavingInput(ctx);
        return;
    }
    uint32_t block = Block(ctx, kPause), count = R32(block + 4);
    uint32_t at = FindItem(block, kItem), exit = FindItem(block, kExitItem);
    Pointer m = TakeMouse();
    bool leaving = exit < count && RowClicked(m, PauseY(exit, count));
    bool clicked = leaving || (at < count && RowClicked(m, PauseY(at, count)));
    if (WaitRelease(ctx)) return;
    leaving |= R32(block) == exit && !clicked;
    if (leaving) at = exit;
    if (!R32(block + 0x64) && at < count) {
        bool leave = (CallThis(ctx, R32(kPad), 0x2DDA0) & 0xFF) || Pressed(ctx, 0xC);
        if (!leave && (clicked || (R32(block) == at && Pressed(ctx, 7)))) {
            Call(ctx, 0x1A580);
            Call(ctx, 0x6D480, {R32(block + 0x4C)});
            if (uint32_t v = CallThis(ctx, kVibration, 0x22BA0, {R32(block + 0x58)})) W32(v + 8, 0);
            W32(block, at);
            if (leaving) AskExit(ctx, "Quit to desktop? Progress since the last save will be lost.");
            else OpenFrom(ctx);
            return;
        }
    }
    Original(ctx, base, original);
}

// ---- main menu: Quit to Desktop as its last row

constexpr uint32_t kMainSlots = 14, kPhase = 0x48;  // phases: 0 opening, 1 up, 2 closing, 5 a message over it

// the game fills the list once, at its start
uint32_t MainBlock(X86Context& ctx) {
    uint32_t block = Block(ctx, kMainMenu), count = R32(block + 4);
    if (count && count < kMainSlots && R32(block + 4 + count * 4) != kExitItem) {
        W32(block + 8 + count * 4, kExitItem);
        W32(block + 4, count + 1);
    }
    return block;
}

void MainDraw(X86Context& ctx, uint8_t* base, X86Func* original) {
    uint32_t block = MainBlock(ctx), count = R32(block + 4), phase = R32(block + kPhase);
    if (!count) {
        Original(ctx, base, original);
        return;
    }
    bool leaving = Leaving();
    W32(block + 4, leaving ? 0 : count - 1);
    Original(ctx, base, original);
    W32(block + 4, count);
    if (leaving) DrawQuestion(ctx, 1.0f);
    if (leaving || phase == 5) return;
    float f = phase == 0 || phase == 2 ? std::clamp(GF(Block(ctx, 0) + 4) * 5, 0.0f, 1.0f) : 1.0f;
    bool on = R32(block) == count - 1;
    Write(ctx, L"Quit to Desktop", 0.5f, 0.5f + 0.06f * float(count - 1), RowColour(ctx, on, false, f * f),
          {.size = on ? 0.55f : 0.5f, .centred = true, .from_top = true});
}

void MainInput(X86Context& ctx, uint8_t* base, X86Func* original) {
    uint32_t block = MainBlock(ctx);
    if (R8(kPadThere) && R32(block + kPhase) != 5) {
        if (Leaving()) {
            W32(Block(ctx, 0) + 0x110C, 0);  // the 30 idle seconds to the film start over
            LeavingInput(ctx);
            return;
        }
        if (WaitRelease(ctx)) return;
        if (R32(block) == R32(block + 4) - 1 && (CallThis(ctx, R32(kPad), 0x2DD00) & 0xFF)) {
            AskExit(ctx, "Quit to desktop?");
            return;
        }
    }
    Original(ctx, base, original);
}

void MenuEntered() {
    CloseAll();
    g_title_row = g_wait_release = false;
}

}  // namespace

void Open(const Page& page) {
    g_stack.push_back({&page, 0, 0, Now()});
    if (page.rows[0].kind == Kind::Header) g_stack.back().selected = 1;
    SetPageOpen(true);
}

void Ask(const char* text, void (*yes)(), void (*no)(), int seconds) {
    g_question = {text, yes, no, seconds ? Now() + seconds : 0, false};
}

void Used(Device device) { g_device = device; }
Device CurrentDevice() { return g_device; }

// held for a second: a capital letter typed elsewhere while the game starts must not cost the player their settings.
// Tests run beside someone's typing and never ask
bool ShiftHeld() {
    if (std::getenv("ALTERECHO_OFFSCREEN")) return false;
    for (int i = 0; i < 50; i++) {
        if (!(GetAsyncKeyState(VK_SHIFT) & 0x8000)) return false;
        Sleep(20);
    }
    return true;
}

void Start() {
    bool relaunched = std::wcsstr(GetCommandLineW(), L"--relaunched") != nullptr;
    const char* why = nullptr;
    if (std::wcsstr(GetCommandLineW(), L"--reset-pc-settings")) why = "--reset-pc-settings";
    else if (!relaunched && ShiftHeld()) why = "Shift held at start";
    if (!why || relaunched) return;
    RestoreEverything();
    LOGR("PC settings restored to their defaults (%s)", why);
}

// window thread
bool Message(void* hwnd, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t* result) {
    if (app::panel::Message(hwnd, msg, wp, lp, result)) return true;
    if (keyboard::Message(hwnd, msg, wp, lp, result)) return true;
    // for tests: the window stays out of the way whatever its size and mode
    static const bool off_screen = std::getenv("ALTERECHO_OFFSCREEN") != nullptr;
    // and gives the focus back to whatever had it when the game started
    static const HWND before = off_screen ? GetForegroundWindow() : nullptr;
    if (before && msg == WM_ACTIVATE && LOWORD(wp) != WA_INACTIVE) SetForegroundWindow(before);
    if (off_screen && msg == WM_WINDOWPOSCHANGING) {
        auto* p = reinterpret_cast<WINDOWPOS*>(lp);
        p->x = -20000;
        p->y = 0;
        p->flags = (p->flags | SWP_NOACTIVATE) & ~SWP_NOMOVE;
        *result = 0;
        return true;
    }
    if (app::panel::IsOpen()) return false;
    if (msg == WM_SETCURSOR && LOWORD(lp) == HTCLIENT && MenuUp()) {
        SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
        *result = 1;
        return true;
    }
    // a drag may leave the window. Outside the lock: both calls send WM_CAPTURECHANGED back here
    if (msg == WM_LBUTTONDOWN && g_page_open) SetCapture(static_cast<HWND>(hwnd));
    if (msg == WM_LBUTTONUP && GetCapture() == hwnd) ReleaseCapture();
    std::lock_guard lock(g_mouse_lock);
    int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
    switch (msg) {
        case WM_KEYDOWN:
            if (wp != VK_ESCAPE || (lp & (1 << 30)) || !g_page_open) return false;
            g_mouse.back = true;
            g_device = Device::Keys;
            *result = 0;
            return true;
        case WM_MOUSEMOVE:
            if (x == g_mouse.x && y == g_mouse.y) return false;  // Windows repeats it when windows change
            g_mouse.moved = true;
            break;
        case WM_LBUTTONDOWN:
            g_mouse.left++;
            g_mouse.down = true;
            break;
        case WM_LBUTTONUP: g_mouse.down = false; break;
        case WM_CAPTURECHANGED: g_mouse.down = false; return false;
        case WM_RBUTTONDOWN: g_mouse.right++; break;
        case WM_MOUSEWHEEL: g_mouse.wheel += GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1; break;
        default: return false;
    }
    if (msg != WM_MOUSEWHEEL) g_mouse.x = x, g_mouse.y = y;  // the wheel's are screen coordinates
    if (MenuUp()) g_device = Device::Mouse;
    return false;
}

}  // namespace pcmenu

// ---- hooks

X86_EXTERN_FUNC(__imp__sub_000B53F0);
X86_EXTERN_FUNC(__imp__sub_000B5750);
X86_EXTERN_FUNC(__imp__sub_000C9D90);
X86_EXTERN_FUNC(__imp__sub_000B3E40);
X86_EXTERN_FUNC(__imp__sub_000B41E0);
X86_EXTERN_FUNC(__imp__sub_000B4540);
X86_EXTERN_FUNC(__imp__sub_000B46E0);
X86_EXTERN_FUNC(__imp__sub_0001C4D0);
X86_EXTERN_FUNC(__imp__sub_0001CD10);
X86_EXTERN_FUNC(__imp__sub_0001D230);
X86_EXTERN_FUNC(__imp__sub_0001D160);

X86_FUNC(sub_000B53F0) {  // main menu: draw
    pcmenu::MainDraw(ctx, base, __imp__sub_000B53F0);
    ctx.esp += 4;
}
X86_FUNC(sub_000B5750) {  // input
    pcmenu::MainInput(ctx, base, __imp__sub_000B5750);
    ctx.esp += 4;
}
X86_FUNC(sub_000C9D90) {  // the gun form's aim, each frame
    keyboard::GunForm();
    __imp__sub_000C9D90(ctx, base);
}
X86_FUNC(sub_000B3E40) {  // title Options: draw
    pcmenu::TitleDraw(ctx, base, __imp__sub_000B3E40);
    ctx.esp += 4;
}
X86_FUNC(sub_000B41E0) {  // input
    pcmenu::TitleInput(ctx, base, __imp__sub_000B41E0);
    ctx.esp += 4;
}
X86_FUNC(sub_000B4540) {  // enter
    pcmenu::MenuEntered();
    __imp__sub_000B4540(ctx, base);
}
X86_FUNC(sub_000B46E0) {  // exit
    pcmenu::MenuEntered();
    __imp__sub_000B46E0(ctx, base);
}
X86_FUNC(sub_0001C4D0) {  // pause menu: draw
    pcmenu::PauseDraw(ctx, base, __imp__sub_0001C4D0);
    ctx.esp += 4;
}
X86_FUNC(sub_0001CD10) {  // input
    pcmenu::PauseInput(ctx, base, __imp__sub_0001CD10);
    ctx.esp += 4;
}
X86_FUNC(sub_0001D230) {  // enter
    pcmenu::MenuEntered();
    __imp__sub_0001D230(ctx, base);
    uint32_t block = pcmenu::Block(ctx, pcmenu::kPause);
    pcmenu::InsertItem(block, pcmenu::kItem);
    pcmenu::InsertItem(block, pcmenu::kExitItem);
}
X86_FUNC(sub_0001D160) {  // exit
    pcmenu::MenuEntered();
    uint32_t block = pcmenu::Block(ctx, pcmenu::kPause);
    pcmenu::RemoveItem(block, pcmenu::kItem);
    pcmenu::RemoveItem(block, pcmenu::kExitItem);
    __imp__sub_0001D160(ctx, base);
}
