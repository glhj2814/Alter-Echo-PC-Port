#include "game/button_pictures.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <future>
#include <utility>
#include <vector>

#include "app/app.h"
#include "common/button_art.h"
#include "common/keyboard.h"
#include "common/options.h"
#include "core/log.h"
#include "game/pc_menu.h"
#include "gpu/texture.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

namespace buttons {
namespace {

using kernel::R32;
using kernel::W32;
using Clock = std::chrono::steady_clock;

float RF(uint32_t va) { return std::bit_cast<float>(R32(va)); }
uint32_t F(float v) { return std::bit_cast<uint32_t>(v); }
uint32_t R16(uint32_t va) { return *static_cast<const uint16_t*>(kernel::HostPtr(va)); }

// ---- characters

constexpr uint32_t kControls = 0xE000, kGun = 0xE020, kGroups = 0xE040, kKeys = 0xE100, kPad = 0xE200, kFirst = kControls, kEnd = 0xE240;

struct Shown {
    uint32_t picture = 0;
    std::wstring label;
    bool operator==(const Shown&) const = default;
};

std::wstring ShortName(int key) {
    constexpr std::pair<int, const wchar_t*> kShort[] = {
        {VK_LSHIFT, L"L SHIFT"}, {VK_RSHIFT, L"R SHIFT"}, {VK_LCONTROL, L"L CTRL"}, {VK_RCONTROL, L"R CTRL"},
        {VK_LMENU, L"L ALT"},    {VK_RMENU, L"R ALT"},    {VK_BACK, L"BKSP"},       {VK_CAPITAL, L"CAPS"},
        {VK_INSERT, L"INS"},     {VK_DELETE, L"DEL"},     {VK_PRIOR, L"PG UP"},     {VK_NEXT, L"PG DN"},
        {VK_SCROLL, L"SCROLL"},  {VK_XBUTTON1, L"MOUSE 4"}, {VK_XBUTTON2, L"MOUSE 5"}};
    for (auto [k, name] : kShort)
        if (k == key) return name;
    constexpr std::pair<int, wchar_t> kArrows[] = {{VK_UP, buttonart::kArrowUp}, {VK_DOWN, buttonart::kArrowDown},
                                                   {VK_LEFT, buttonart::kArrowLeft}, {VK_RIGHT, buttonart::kArrowRight}};
    for (auto [k, arrow] : kArrows)
        if (k == key) return std::wstring(1, arrow);
    return keyboard::NameOfKey(key);
}

Shown KeyPicture(int key) {
    if (key == VK_LBUTTON) return {buttonart::MouseLeft, {}};
    if (key == VK_RBUTTON) return {buttonart::MouseRight, {}};
    if (key == VK_MBUTTON) return {buttonart::MouseMiddle, {}};
    return {buttonart::Key, ShortName(key)};
}

Shown PadPicture(int source) {
    return {uint32_t(source) + (keyboard::PlayStation() ? buttonart::kSet : 0), {}};
}

// four keys side by side when each is one character, else their names on one cap
Shown KeysPicture(std::array<int, 4> controls) {
    Shown s{buttonart::Keys, {}};
    std::wstring names;
    bool each = true;
    for (int c : controls) {
        std::wstring name = ShortName(keyboard::Key(c));
        each &= name.size() == 1;
        s.label += name;
        names += (names.empty() ? L"" : L" ") + name;
    }
    return each ? s : Shown{buttonart::Key, names};
}

Shown Resolve(uint32_t code) {
    using namespace keyboard;
    bool pad = pcmenu::CurrentDevice() == pcmenu::Device::Pad;
    if (code >= kPad) return PadPicture(int(code - kPad));
    if (code >= kKeys) return KeyPicture(int(code - kKeys));
    Layout layout = CurrentLayout();
    // the texts of the menus and of Time Dilation tell what the buttons do in play
    if (layout == Layout::Plain && pc::g_modern_controls) layout = Layout::Form;
    if (code < kGroups) {
        int control = code >= kGun ? ControlFor(int(code - kGun), pc::g_modern_controls ? Layout::Gun : Layout::Plain)
                                   : ControlFor(int(code - kControls), layout);
        return pad ? PadPicture(Source(control)) : KeyPicture(Key(control));
    }
    Group g = Group(code - kGroups);
    // in a gun node the Modern controls aim with the right stick and zoom with the left
    if (layout == Layout::Node && g != Group::Dpad) g = g == Group::LeftStick ? Group::RightStick : Group::LeftStick;
    if (g == Group::Dpad) return pad ? Shown{buttonart::Dpad, {}} : KeysPicture({Up, Left, Down, Right});
    bool left = g == Group::LeftStick;
    if (pad) return {left != pc::g_swap_sticks ? buttonart::LeftStick : buttonart::RightStick, {}};
    if (!left && pc::g_mouse_camera) return {buttonart::MouseMove, {}};
    return left ? KeysPicture({LeftUp, LeftLeft, LeftDown, LeftRight}) : KeysPicture({RightUp, RightLeft, RightDown, RightRight});
}

bool Ours(uint32_t code) { return code >= kFirst && code < kEnd; }

// what a round thing's width has to be on the game's screen, which is stretched to the display's shape
float Squeeze() { return (4.0f / 3.0f) / pc::MenuAspect(); }

// ---- textures

// Each picture is drawn at the size it has on the screen into the corner of a texture. They are reused when nothing has
// drawn them for a while: the renderer may be frames behind and reads them late.
struct Slot {
    uint32_t data = 0, side_w = 0, side_h = 0;
    Shown shown;
    uint32_t w = 0, h = 0;  // of the picture in it
    double used = -1e9;
};
struct Size {
    uint32_t w, h, most;
};
constexpr Size kSizes[] = {{64, 64, 32}, {128, 64, 12}, {128, 128, 24}, {256, 128, 16}, {256, 256, 12},
                           {512, 256, 6}, {512, 512, 2}, {1024, 1024, 1}};
constexpr double kIdle = 0.5;
std::vector<Slot> g_slots;
uint32_t g_records = 0;  // glyph records, one per character
bool g_failed = false;

double Now() { return std::chrono::duration<double>(Clock::now().time_since_epoch()).count(); }

// from the kernel's own range: the console's 64 MB stay the game's
uint32_t Room(uint32_t bytes) {
    bytes = (bytes + 0xFFF) & ~0xFFFu;
    uint32_t va = mem::AllocSystem(bytes, 0x1000);
    if (va) mem::LeaveOut(bytes);  // nor does it find less of them free
    return va;
}

// what one texture can hold without the game's drawing function seeing a coordinate past its edge, and with a clear
// margin of a pixel of the game's at the right and the bottom, up to a display 7680 wide
constexpr uint32_t kMargin = 12;
uint32_t Usable(uint32_t side) { return side - side / 32 - 1 - kMargin; }

Slot* FreeSlot(uint32_t w, uint32_t h, double now) {
    for (const Size& size : kSizes) {
        if (&size != std::end(kSizes) - 1 && (w > Usable(size.w) || h > Usable(size.h))) continue;
        Slot* oldest = nullptr;
        uint32_t count = 0;
        for (Slot& s : g_slots) {
            if (s.side_w != size.w || s.side_h != size.h) continue;
            count++;
            if (!oldest || s.used < oldest->used) oldest = &s;
        }
        if (oldest && now - oldest->used > kIdle) return oldest;
        if (count >= size.most) continue;  // a bigger one will do
        uint32_t data = Room(size.w * size.h * 4);
        if (!data) return nullptr;
        g_slots.push_back({data, size.w, size.h, {}, 0, 0, -1e9});
        return &g_slots.back();
    }
    return nullptr;
}

// the console's order of a texture's pixels: the bits of x and y take turns, the longer side keeps its rest
void Swizzle(const std::vector<uint32_t>& px, uint32_t w, uint32_t h, const Slot& s) {
    auto spread = [&](uint32_t v, bool of_y) {
        uint32_t out = 0, at = 0;
        for (uint32_t bit = 1; bit < std::max(s.side_w, s.side_h); bit <<= 1) {
            if (bit < s.side_w) {
                if (!of_y && (v & bit)) out |= 1u << at;
                at++;
            }
            if (bit < s.side_h) {
                if (of_y && (v & bit)) out |= 1u << at;
                at++;
            }
        }
        return out;
    };
    auto* to = static_cast<uint32_t*>(kernel::HostPtr(s.data));
    uint32_t wide = std::min(w + kMargin + 2, s.side_w), high = std::min(h + kMargin + 2, s.side_h);
    std::vector<uint32_t> xs(wide);
    for (uint32_t x = 0; x < wide; x++) xs[x] = spread(x, false);
    for (uint32_t y = 0; y < high; y++) {
        uint32_t row = spread(y, true);
        const uint32_t* from = y < h ? &px[size_t(y) * w] : nullptr;
        for (uint32_t x = 0; x < wide; x++) to[row | xs[x]] = from && x < w ? from[x] : 0;
    }
}

struct Ahead {
    Shown shown;
    uint32_t w = 0, h = 0;
    std::future<std::vector<uint32_t>> px;
} g_ahead;

struct Pixels {
    uint32_t w, h;
};
Pixels SizeOnScreen(float w, float h) {
    float scale = app::RenderScale(480);
    return {std::max(uint32_t(std::lround(w * scale / Squeeze())), 4u), std::max(uint32_t(std::lround(h * scale)), 4u)};
}

Slot* Take(const Shown& shown, Pixels size) {
    size.w = std::min(size.w, Usable(1024));
    size.h = std::min(size.h, Usable(1024));
    double now = Now();
    for (Slot& s : g_slots)
        if (s.w == size.w && s.h == size.h && s.shown == shown) {
            s.used = now;
            return &s;
        }
    Slot* s = FreeSlot(size.w, size.h, now);
    if (!s) return nullptr;
    std::vector<uint32_t> px;
    if (g_ahead.px.valid() && g_ahead.shown == shown && g_ahead.w == size.w && g_ahead.h == size.h) px = g_ahead.px.get();
    else px = buttonart::Draw(shown.picture, size.w, size.h, shown.label);
    Swizzle(px, size.w, size.h, *s);
    s->shown = shown;
    s->w = size.w;
    s->h = size.h;
    s->used = now;
    static const bool log = std::getenv("ALTERECHO_LOG_BUTTONS") != nullptr;
    if (log) LOGR("button picture %X, %u x %u: %.2f ms, %zu textures", shown.picture, size.w, size.h, (Now() - now) * 1000, g_slots.size());
    return s;
}

// ---- drawing with the game's own function

constexpr uint32_t kRenderer = 0x265360, kTextDrawer = 0x46A858, kPictureOfA = 0x1528;
constexpr uint32_t kFormat = 0x00010620;  // one level, A8R8G8B8 in the console's order, two dimensions

uint32_t Method(X86Context& ctx, uint32_t offset, std::initializer_list<uint32_t> args) {
    uint32_t r = R32(kRenderer), ecx = ctx.ecx;
    ctx.ecx = r;
    uint32_t out = kernel::CallGuest(ctx, R32(R32(r) + offset), args);
    ctx.ecx = ecx;
    return out;
}

// whole pixels of the game's screen: x1 and y1 are the last ones drawn
struct Place {
    int x0, y0, x1, y1;
};

// The renderer takes a picture of its own list. One of the game's button pictures stands in: for the length of the call
// its texture header points at our pixels, and the draw has read it by the time the call returns.
// The picture's own place is p; clip, when given, is the part of the screen that may be drawn to.
void Quad(X86Context& ctx, Slot& s, Place p, float alpha, bool mirror, const Clip* clip) {
    uint32_t handle = R32(kTextDrawer + kPictureOfA), renderer = R32(kRenderer);
    uint32_t entry = renderer + (handle & R32(0x3180FC)) * 16;
    if (handle == 0xFFFFFFFF) return;
    // the game loads a picture when it is first drawn, and nothing else draws this one any more
    uint32_t ecx = ctx.ecx;
    ctx.ecx = renderer;
    kernel::CallGuest(ctx, 0x6D230, {handle, 0, 0});
    ctx.ecx = ecx;
    if (R32(entry + 0x1538) != handle) {
        static bool told = false;
        if (!told) LOGE("button pictures: the game's picture %X did not load, none are drawn", handle);
        told = true;
        return;
    }
    uint32_t texture = R32(entry + 0x153C);
    if (!texture) return;
    uint32_t w = std::max(R16(entry + 0x1544), 1u), h = std::max(R16(entry + 0x1546), 1u);
    uint32_t esp = ctx.esp;
    ctx.esp = (ctx.esp - 64) & ~15u;
    uint32_t colours = ctx.esp;
    for (uint32_t i = 0; i < 16; i++) W32(colours + i * 4, F(i % 4 == 3 ? alpha : 1.0f));

    uint8_t kept[20];
    uint8_t* header = static_cast<uint8_t*>(kernel::HostPtr(texture));
    std::memcpy(kept, header, sizeof(kept));
    W32(texture + 4, mem::PhysicalFromVirtual(s.data));
    W32(texture + 12, kFormat | uint32_t(std::countr_zero(s.side_w)) << 20 | uint32_t(std::countr_zero(s.side_h)) << 24);
    W32(texture + 16, 0);
    static std::vector<std::pair<uint32_t, Shown>> marked;  // what the renderer was last told is in a texture
    auto m = std::find_if(marked.begin(), marked.end(), [&](const auto& e) { return e.first == s.data; });
    Shown now{s.shown.picture, s.shown.label + L'|' + std::to_wstring(s.w) + L'x' + std::to_wstring(s.h)};
    if (m == marked.end()) m = marked.insert(marked.end(), {s.data, {}});
    if (m->second != now) {
        m->second = now;
        gpu::MarkDirty(texture);
    }
    // pixels of the picture for one of the game's
    float px = float(s.w) / (float(p.x1 - p.x0) + 0.5f), py = float(s.h) / (float(p.y1 - p.y0) + 0.5f);
    // Upscaled, a sprite's far edge repeats what its last whole pixel shows (QuadHlsl): one more, of the clear margin
    Place d{p.x0, p.y0, p.x1 + (mirror ? 0 : 1), p.y1 + 1};
    if (clip) d = {std::max(d.x0, clip->x0), std::max(d.y0, clip->y0), std::min(d.x1, clip->x1 - 1), std::min(d.y1, clip->y1 - 1)};
    if (d.x0 <= d.x1 && d.y0 <= d.y1) {
        auto u = [&](float x) {
            float at = (x - float(p.x0)) * px;
            return (mirror ? std::max(float(s.w) - at, 0.0f) : at) / float(s.side_w);
        };
        auto v = [&](float y) { return (y - float(p.y0)) * py / float(s.side_h); };
        // the function takes half a pixel of the picture it thinks it draws off the far edge
        float du = 0.5f / float(w), dv = 0.5f / float(h);
        Method(ctx, 0xBC, {1, 0});
        Method(ctx, 0xB4, {5});
        Method(ctx, 0x114, {handle, uint32_t(d.x0), uint32_t(d.x1), uint32_t(d.y0), uint32_t(d.y1), F(u(float(d.x0))), F(v(float(d.y0))),
                            F(u(float(d.x1) + 0.5f) + du), F(v(float(d.y1) + 0.5f) + dv), colours});
    }
    std::memcpy(header, kept, sizeof(kept));
    ctx.esp = esp;
}

void DrawShown(X86Context& ctx, const Shown& shown, float x, float y, float w, float h, float alpha, const Clip* clip = nullptr) {
    // whole pixels of the game's screen, the far edge counting half of its last one. The size does not follow the
    // place: something that moves keeps its one picture
    bool mirror = w < 0;
    int wide = std::max(int(std::lround(std::abs(w) - 0.5f)), 0), high = std::max(int(std::lround(h - 0.5f)), 0);
    int x0 = int(std::lround(x)) - (mirror ? wide : 0), y0 = int(std::lround(y));
    if (Slot* s = Take(shown, SizeOnScreen(float(wide) + 0.5f, float(high) + 0.5f)))
        Quad(ctx, *s, {x0, y0, x0 + wide, y0 + high}, alpha, mirror, clip);
}

// ---- glyphs

constexpr uint32_t kRecord = 0x18, kAdvance = 0xD;

uint32_t RecordOf(uint32_t code) { return g_records + (code - kFirst) * kRecord; }

void FillRecord(uint32_t font, uint32_t code) {
    Shown s = Resolve(code);
    uint32_t line = std::min(R32(font + 0x420), 255u);
    float wide = float(line) * buttonart::Shape(s.picture, s.label) * Squeeze();
    auto* r = static_cast<uint8_t*>(kernel::HostPtr(RecordOf(code)));
    std::memset(r, 0, kRecord);
    r[kAdvance] = r[0xE] = uint8_t(std::clamp(wide + 0.5f, 1.0f, 255.0f));
    r[0xF] = uint8_t(line);
}

// a text drawn from a colour with less than full alpha at each corner
float Alpha(uint32_t colours) { return std::clamp(RF(colours + 12), 0.0f, 1.0f); }

}  // namespace

bool Ready() {
    if (g_records || g_failed) return g_records != 0;
    g_records = Room((kEnd - kFirst) * kRecord);
    g_failed = !g_records;
    if (g_failed) LOGE("button pictures: no memory for them, the game's own stay");
    return g_records != 0;
}

wchar_t ControlChar(int control) { return wchar_t(kControls + uint32_t(control)); }
wchar_t GunChar(int control) { return wchar_t(kGun + uint32_t(control)); }
wchar_t GroupChar(Group group) { return wchar_t(kGroups + uint32_t(group)); }
wchar_t PadChar(int source) { return wchar_t(kPad + uint32_t(source)); }
wchar_t KeyChar(int key) { return wchar_t(kKeys + uint32_t(key & 0xFF)); }

void Draw(X86Context& ctx, uint32_t picture, float x, float y, float w, float h, float alpha, const Clip& clip) {
    DrawShown(ctx, {picture, {}}, x, y, w, h, alpha, &clip);
}

void Prepare(uint32_t picture, float w, float h) {
    int x1 = int(std::lround(w - 0.5f)), y1 = int(std::lround(h - 0.5f));
    Pixels p = SizeOnScreen(float(x1) + 0.5f, float(y1) + 0.5f);
    p.w = std::min(p.w, Usable(1024));
    p.h = std::min(p.h, Usable(1024));
    if (g_ahead.px.valid() && g_ahead.shown.picture == picture && g_ahead.w == p.w && g_ahead.h == p.h) return;
    for (const Slot& s : g_slots)
        if (s.shown.picture == picture && s.w == p.w && s.h == p.h) return;
    g_ahead = {{picture, {}}, p.w, p.h,
               std::async(std::launch::async, [=] { return buttonart::Draw(picture, p.w, p.h); })};
}

}  // namespace buttons

X86_EXTERN_FUNC(__imp__sub_000E78D0);
X86_EXTERN_FUNC(__imp__sub_000E3E00);
X86_EXTERN_FUNC(__imp__sub_000E5F20);

// thiscall: a font's record of a character, into the caller's pointer; returns its number, which looks up the kerning
X86_FUNC(sub_000E78D0) {
    using namespace buttons;
    uint32_t code = R32(ctx.esp + 4) & 0xFFFF, out = R32(ctx.esp + 8), font = ctx.ecx;
    bool ours = Ours(code) && g_records;
    if (ours) W32(ctx.esp + 4, ' ');
    __imp__sub_000E78D0(ctx, base);
    if (!ours) return;
    FillRecord(font, code);
    W32(out, RecordOf(code));
}

// (text, x, y, glyph, four colours, picture): draws one character
X86_FUNC(sub_000E3E00) {
    using namespace buttons;
    uint32_t a = ctx.esp + 4, glyph = R32(a + 12);
    if (!g_records || glyph < g_records || glyph >= RecordOf(kEnd)) {
        __imp__sub_000E3E00(ctx, base);
        return;
    }
    uint32_t text = R32(a), code = kFirst + (glyph - g_records) / kRecord;
    float wide = float(*static_cast<uint8_t*>(kernel::HostPtr(glyph + kAdvance))) * RF(text + 0x82C);
    DrawShown(ctx, Resolve(code), RF(a + 4), RF(a + 8), wide, RF(text + 0x86C), Alpha(R32(a + 16)));
    ctx.esp += 4 + 6 * 4;
}

// thiscall: draws a text. It keeps where its characters go until it is changed, but what a button's picture shows, and
// so its width, changes with the device in use
X86_FUNC(sub_000E5F20) {
    using namespace buttons;
    uint32_t text = R32(ctx.esp + 4);
    if (g_over_picture && text) {
        // the game's drop shadow (sub_000E35A0), and stronger than the grey it has on black
        W32(text + 0x7E8, R32(text + 0x7E8) | 1);
        W32(text + 0x848, 2);
        W32(text + 0x84C, 2);
        for (uint32_t corner = 0; corner < 4; corner++) {
            uint32_t alpha = text + 0x7EC + corner * 16 + 12;
            W32(alpha, std::bit_cast<uint32_t>(std::min(1.0f, RF(alpha) * 1.6f)));
        }
        *static_cast<uint8_t*>(kernel::HostPtr(text + 0x85E)) = 0;
    }
    if (g_records && text) {
        const auto* c = static_cast<const uint16_t*>(kernel::HostPtr(text + 0xCC));
        for (int i = 0; i < 300 && c[i]; i++)
            if (Ours(c[i])) {
                *static_cast<uint8_t*>(kernel::HostPtr(text + 0x85E)) = 0;
                break;
            }
    }
    __imp__sub_000E5F20(ctx, base);
}
