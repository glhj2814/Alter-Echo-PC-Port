// Films and story scenes without black bars on a wide screen, and new controllers in two films.
// Two tutorial films show the first Xbox's controller. A controller of today, in the set of the one in use, is drawn
// over it frame by frame: it slides in and out with the film's, and its buttons light up when the film's do.
#include <algorithm>
#include <bit>
#include <cmath>
#include <iterator>
#include <span>

#include "app/app.h"
#include "common/button_art.h"
#include "common/keyboard.h"
#include "common/options.h"
#include "game/button_pictures.h"
#include "game/skip.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

namespace {

using namespace buttonart;
using kernel::R32;

// Positions are pixels of the 640 x 480 film. The controller itself is measured in those of SYNCHN.BIK; the other film
// shows it smaller, then larger and stretched
struct View {
    float x, y;    // the middle of the four buttons
    float sx, sy;  // against SYNCHN.BIK
};
constexpr View kSync{522.5f, 379, 1, 1}, kSmall{544.3f, 363, 0.79f, 0.79f}, kLarge{503.3f, 363.5f, 1.245f, 1.12f};
constexpr float kApart = 20.5f, kFaceSize = 21.5f;                    // the four buttons from their middle, and across
constexpr float kFromMiddle = -76, kFromTop = 310 - 379.0f;           // the body from the middle of the four buttons
constexpr float kBodyWide = 142, kBodyHigh = 214;

enum Mark { MarkA, MarkB, MarkX, MarkY, MarkFaces, MarkRight };
struct Event {
    int from, to;
    Mark mark;
    bool ring;  // a red ring around it, else it lights up
};

struct Scene {
    int from, to;
    View view;
    float in_x, in_y;    // where it slides in from, per frame before still, see Slide
    int still, leaves;   // frames: in place, starts to leave
    bool eased;          // the slide of the small one
    int fade_from, fade_to;  // the body alone, then the four buttons stay on their disc
    int disc_until, disc_gone;  // the disc fades out between these
    std::span<const Event> events;
};

constexpr Event kSmallEvents[] = {{573, 587, MarkRight, true}, {603, 617, MarkRight, true}, {633, 647, MarkRight, true}};
constexpr Event kLargeEvents[] = {
    {1183, 1225, MarkFaces, true}, {1279, 1292, MarkY, true}, {1294, 1310, MarkA, true}, {1318, 1331, MarkX, true},
    {1333, 1349, MarkB, true},     {1577, 1634, MarkX, false}, {1763, 1819, MarkY, false}, {1932, 1988, MarkY, false},
    {2102, 2160, MarkB, false},    {2260, 2319, MarkB, false}};
constexpr Event kSyncEvents[] = {
    {502, 517, MarkY, false}, {531, 546, MarkX, false}, {555, 569, MarkX, false}, {589, 614, MarkA, false},
    {630, 644, MarkX, false}, {779, 786, MarkY, false}, {790, 797, MarkA, false}, {811, 818, MarkX, false},
    {821, 828, MarkB, false}};

constexpr int kNever = 1 << 30;
constexpr Scene kTimeDilation[] = {
    {545, 672, kSmall, 0, 0, 564, 653, true, kNever, kNever, kNever, kNever, kSmallEvents},
    {1100, 2345, kLarge, 5.1f, 9.25f, 1128, 2321, false, 1364, 1384, kNever, kNever, kLargeEvents},
};
constexpr Scene kSynch[] = {{460, 888, kSync, 4.1f, 8.6f, 483, kNever, false, 679, 706, 846, 886, kSyncEvents}};

// how far the small one is from its place, by frames before it stands still
constexpr float kEase[][2] = {{0, 0}, {0, 1}, {1, 4}, {3, 9}, {5, 15}, {7, 22}, {10, 30}, {13, 39}, {17, 48}, {20, 59},
                              {24, 70}, {28, 82}, {32, 94}, {36, 106}, {41, 119}, {45, 132}, {50, 145}, {55, 159}, {60, 174}};

float Fade(int frame, int from, int to) {
    return from == kNever ? 1 : std::clamp(float(to - frame) / float(to - from), 0.0f, 1.0f);
}

struct Placer {
    X86Context& ctx;
    float x0, y0, kx, ky;  // the film's place on the game's screen
    View v;
    buttons::Clip film;  // the game does not clear the border around it
    // a picture by its middle and size in the controller's own pixels, from the middle of the four buttons
    void Put(uint32_t picture, float x, float y, float w, float h, float alpha) const {
        float wide = w * v.sx * kx, high = h * v.sy * ky;
        buttons::Draw(ctx, picture, x0 + (v.x + x * v.sx) * kx - std::abs(wide) / 2 + (wide < 0 ? -wide : 0),
                      y0 + (v.y + y * v.sy) * ky - high / 2, wide, high, alpha, film);
    }
};

struct Spot {
    float x, y;
};
constexpr Spot kFaces[] = {{0, kApart}, {kApart, 0}, {-kApart, 0}, {0, -kApart}};  // A B X Y
constexpr Spot kStickLeft{-153.5f, 0}, kPadLeft{-116.5f, 44.5f}, kStickRight{-40.5f, 44};

// the button that does now what the film shows this one doing
int Place(Mark mark) {
    int source = keyboard::Source(keyboard::A + int(mark));
    return source >= keyboard::A && source <= keyboard::Y ? source - keyboard::A : int(mark);
}

void DrawScene(const Placer& p, const Scene& s, int frame) {
    bool ps = keyboard::PlayStation();
    // the film's own fades with it and must not show through
    float body = std::sqrt(Fade(frame, s.fade_from, s.fade_to)), disc = Fade(frame, s.disc_until, s.disc_gone);
    if (body > 0) {
        float x = kFromMiddle, y = kFromTop + kBodyHigh / 2;
        p.Put(BodyHalf, x + kBodyWide / 2, y, kBodyWide, kBodyHigh, body);
        p.Put(BodyHalf, x - kBodyWide / 2, y, -kBodyWide, kBodyHigh, body);
        Spot left = ps ? kPadLeft : kStickLeft, cross = ps ? kStickLeft : kPadLeft;
        p.Put(Stick, left.x, left.y, 40, 40, body);
        p.Put(Stick, kStickRight.x, kStickRight.y, 40, 40, body);
        p.Put(PlainDpad, cross.x, cross.y, 47, 47, body);
        if (ps) {
            p.Put(Touchpad, x, -13, 62, 31, body);
            p.Put(SmallLine, x - 41, -25, 6, 12, body);
            p.Put(SmallLine, x + 41, -25, 6, 12, body);
        } else {
            p.Put(SmallView, x - 19, 0, 13, 13, body);
            p.Put(SmallMenu, x + 19, 0, 13, 13, body);
        }
    }
    if (body < 1) p.Put(Cluster, 0, 0, 70, 70, disc * (1 - body));
    uint32_t lit = 0;
    for (const Event& e : s.events)
        if (!e.ring && frame >= e.from && frame <= e.to) lit |= 1u << Place(e.mark);
    for (uint32_t i = 0; i < 4; i++)
        p.Put((ps ? PsCross : XboxA) + i + (lit >> i & 1 ? uint32_t(Lit) : 0), kFaces[i].x, kFaces[i].y, kFaceSize, kFaceSize, disc);
    for (const Event& e : s.events) {
        if (!e.ring || frame < e.from || frame > e.to) continue;
        if (e.mark == MarkFaces) p.Put(WideRing, 0, 0, 84, 84, 1);
        else if (e.mark == MarkRight) p.Put(Ring, kStickRight.x, kStickRight.y, 52, 52, 1);
        else p.Put(Ring, kFaces[Place(e.mark)].x, kFaces[Place(e.mark)].y, 28, 28, 1);
    }
}

void Slide(const Scene& s, int frame, float& x, float& y) {
    int away = std::max({s.still - frame, frame - s.leaves, 0});
    if (s.eased) {
        away = std::min(away, int(std::size(kEase)) - 1);
        x = kEase[away][0];
        y = kEase[away][1];
    } else if (frame > s.leaves) {
        x = 5.0f * float(away);
        y = 9.3f * float(away);
    } else {
        x = s.in_x * float(away);
        y = s.in_y * float(away);
    }
}

constexpr uint32_t kWidth = 0, kHeight = 4, kFrames = 8, kDecoded = 0x10;  // in the Bink object; the last frame, from 1

// ---- without black bars

bool FillScreen() { return !pc::g_movie_bars && app::FrameAspect() > 1.5f; }

// The part of a full-screen film a 16:9 screen shows, in its 480 lines. The two story films are wide pictures between
// bars of their own; the two of abstract patterns lose top and bottom; the others need all they show and are stretched.
struct Part {
    uint32_t frames;  // no two films have as many
    float top, bottom;
    bool stretched;
    float side = 0;  // black at the left and right, as a part of the width
};
constexpr Part kParts[] = {{3612, 67, 413, false}, {1100, 67, 413, false}, {8316, 60, 420, false}, {6833, 60, 420, false},
                           {2098, 24, 456, true, 0.0085f}, {4365, 15, 462, true, 0.0085f}, {7581, 15, 462, true}};

// where the whole film has to go for that part to cover the screen: x0, y0, x1, y1 in parts of the screen
void Fill(uint32_t frames, float at[4]) {
    Part p{0, 0, 480, true};
    for (const Part& k : kParts)
        if (k.frames == frames) p = k;
    float high = 480 / (p.bottom - p.top), wide = p.stretched ? 1 : high * (4.0f / 3.0f) / (16.0f / 9.0f);
    wide /= 1 - 2 * p.side;
    at[0] = (1 - wide) / 2;
    at[2] = at[0] + wide;
    at[1] = -p.top / 480 * high;
    at[3] = at[1] + high;
}

}  // namespace

X86_EXTERN_FUNC(__imp__sub_00115930);

// the bars over a story scene, which draws the whole picture behind them. The game has a launch flag against them
X86_FUNC(sub_00115930) {
    constexpr uint32_t kNoBars = 0x1E7B74;
    uint8_t& flag = *static_cast<uint8_t*>(kernel::HostPtr(kNoBars));
    uint8_t was = flag;
    if (FillScreen()) flag = 1;
    __imp__sub_00115930(ctx, base);
    flag = was;
}

X86_EXTERN_FUNC(__imp__sub_0014A240);

// a story scene's subtitles, made for the black bar
X86_FUNC(sub_0014A240) {
    buttons::g_over_picture = FillScreen();
    __imp__sub_0014A240(ctx, base);
    buttons::g_over_picture = false;
}

X86_EXTERN_FUNC(__imp__sub_0006A200);

// thiscall: (film, x0, y0, x1, y1) draws its frame there, in parts of the screen
X86_FUNC(sub_0006A200) {
    uint32_t film = R32(ctx.esp + 4);
    float at[4];
    for (uint32_t i = 0; i < 4; i++) at[i] = std::bit_cast<float>(R32(ctx.esp + 8 + i * 4));
    if (film && R32(film + kWidth) >= 640 && FillScreen()) {
        Fill(R32(film + kFrames), at);
        for (uint32_t i = 0; i < 4; i++) kernel::W32(ctx.esp + 8 + i * 4, std::bit_cast<uint32_t>(at[i]));
    }
    __imp__sub_0006A200(ctx, base);
    struct Last {
        X86Context& ctx;
        ~Last() { skip::DrawOverFilm(ctx); }
    } last{ctx};
    if (!film || R32(film + kWidth) != 640 || R32(film + kHeight) != 480 || !buttons::Ready()) return;
    // by their lengths, which no other film of the game has
    std::span<const Scene> scenes;
    if (R32(film + kFrames) == 3467) scenes = kTimeDilation;
    if (R32(film + kFrames) == 2426) scenes = kSynch;
    int frame = int(R32(film + kDecoded)) - 1;
    // the film's place in whole pixels as the game rounds it (sub_0005BD90), without the last column and row
    buttons::Clip film_at{int(at[0] * 639), int(at[1] * 479), int(at[2] * 639), int(at[3] * 479)};
    Placer p{ctx, float(film_at.x0), float(film_at.y0), float(film_at.x1 - film_at.x0) / 640,
             float(film_at.y1 - film_at.y0) / 480, {}, film_at};
    for (const Scene& s : scenes) {
        p.v = s.view;
        if (frame < s.to && frame + 300 > s.from)
            buttons::Prepare(BodyHalf, kBodyWide * p.v.sx * p.kx, kBodyHigh * p.v.sy * p.ky);
        if (frame < s.from || frame >= s.to) continue;
        float x, y;
        Slide(s, frame, x, y);
        p.v.x += x;
        p.v.y += y;
        DrawScene(p, s, frame);
    }
}
