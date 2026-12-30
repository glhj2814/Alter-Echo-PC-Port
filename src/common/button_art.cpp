#include "button_art.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace buttonart {
namespace {

constexpr float kPi = 3.14159265f;

struct P {
    float x, y;
};
struct Box {
    float l, t, r, b;
};
struct Colour {
    float r, g, b, a = 1;
};
constexpr Colour Rgb(uint32_t c, float a = 1) {
    return {float(c >> 16 & 255) / 255, float(c >> 8 & 255) / 255, float(c & 255) / 255, a};
}
constexpr Colour kBody = Rgb(0x1C1D20), kBodyTop = Rgb(0x34363B), kRim = Rgb(0x7E828A), kInk = Rgb(0xF2F3F5);
constexpr Colour kShade = Rgb(0x4A4D54), kRed = Rgb(0xF0322E);
// A B X Y, then cross circle square triangle
constexpr Colour kFace[] = {Rgb(0x6CC644), Rgb(0xF2504B), Rgb(0x3FA4F0), Rgb(0xFFC42E),
                            Rgb(0x7DB4F2), Rgb(0xFF6A6A), Rgb(0xF58AD6), Rgb(0x45DDA6)};

// distances: negative inside

float Circle(P p, P c, float r) { return std::hypot(p.x - c.x, p.y - c.y) - r; }
// corner radii: top left, top right, bottom right, bottom left
float Rounded(P p, Box b, float tl, float tr, float br, float bl) {
    float cx = (b.l + b.r) / 2, cy = (b.t + b.b) / 2;
    float r = p.x < cx ? (p.y < cy ? tl : bl) : (p.y < cy ? tr : br);
    float dx = std::abs(p.x - cx) - (b.r - b.l) / 2 + r, dy = std::abs(p.y - cy) - (b.b - b.t) / 2 + r;
    return std::min(std::max(dx, dy), 0.0f) + std::hypot(std::max(dx, 0.0f), std::max(dy, 0.0f)) - r;
}
float Rounded(P p, Box b, float r) { return Rounded(p, b, r, r, r, r); }
float Segment(P p, P a, P b) {
    float bx = b.x - a.x, by = b.y - a.y, px = p.x - a.x, py = p.y - a.y, len = bx * bx + by * by;
    float t = len > 0 ? std::clamp((px * bx + py * by) / len, 0.0f, 1.0f) : 0;
    return std::hypot(px - bx * t, py - by * t);
}
float Polygon(P p, const std::vector<P>& v) {
    float d = 1e9f;
    bool in = false;
    for (size_t i = 0, j = v.size() - 1; i < v.size(); j = i++) {
        d = std::min(d, Segment(p, v[j], v[i]));
        if ((v[i].y > p.y) != (v[j].y > p.y) && p.x < (v[j].x - v[i].x) * (p.y - v[i].y) / (v[j].y - v[i].y) + v[i].x) in = !in;
    }
    return in ? -d : d;
}

// ---- the picture being drawn: a height of 1, x to the right, y down

struct Canvas {
    uint32_t w, h;
    float sx, sy, soft;  // units per pixel, and the width of an edge
    std::vector<Colour> px;  // premultiplied
    Canvas(uint32_t w_, uint32_t h_, float shape) : w(w_), h(h_), sx(shape / float(w_)), sy(1.0f / float(h_)),
        soft((sx + sy) / 2), px(size_t(w_) * h_, Colour{0, 0, 0, 0}) {}

    // colour is a Colour or a function of the point; only the pixels of box are looked at
    template <class Distance, class Paint>
    void Fill(Box box, Distance distance, Paint paint, float alpha = 1) {
        int x0 = std::max(0, int((box.l - soft) / sx)), x1 = std::min(int(w), int((box.r + soft) / sx) + 1);
        int y0 = std::max(0, int((box.t - soft) / sy)), y1 = std::min(int(h), int((box.b + soft) / sy) + 1);
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++) {
                P p{(float(x) + 0.5f) * sx, (float(y) + 0.5f) * sy};
                float cover = std::clamp(0.5f - distance(p) / soft, 0.0f, 1.0f) * alpha;
                if (cover <= 0) continue;
                Colour c = paint(p);
                float a = c.a * cover;
                Colour& o = px[size_t(y) * w + size_t(x)];
                o = {c.r * a + o.r * (1 - a), c.g * a + o.g * (1 - a), c.b * a + o.b * (1 - a), a + o.a * (1 - a)};
            }
    }
    template <class Distance>
    void Fill(Box box, Distance distance, const Colour& c, float alpha = 1) {
        Fill(box, distance, [&](P) { return c; }, alpha);
    }
    void Dot(P c, float r, const Colour& colour) {
        Fill({c.x - r, c.y - r, c.x + r, c.y + r}, [&](P p) { return Circle(p, c, r); }, colour);
    }
    void Hoop(P c, float r, float thick, const Colour& colour) {
        float o = r + thick / 2;
        Fill({c.x - o, c.y - o, c.x + o, c.y + o}, [&](P p) { return std::abs(Circle(p, c, r)) - thick / 2; }, colour);
    }
    void Line(P a, P b, float thick, const Colour& colour) {
        float t = thick / 2;
        Fill({std::min(a.x, b.x) - t, std::min(a.y, b.y) - t, std::max(a.x, b.x) + t, std::max(a.y, b.y) + t},
             [&](P p) { return Segment(p, a, b) - t; }, colour);
    }
    void Triangle(P a, P b, P c, float round, const Colour& colour) {
        std::vector<P> v{a, b, c};
        Fill({std::min({a.x, b.x, c.x}) - round, std::min({a.y, b.y, c.y}) - round, std::max({a.x, b.x, c.x}) + round,
              std::max({a.y, b.y, c.y}) + round}, [&](P p) { return Polygon(p, v) - round; }, colour);
    }
};

// ---- letters: strokes in a box 1 high

struct Letter {
    wchar_t c;
    float width;
    const char* strokes;  // M x y, L x y, A cx cy rx ry from to (degrees clockwise from the right)
};
constexpr Letter kLetters[] = {
    {L'A', .74f, "M0 1L.37 0L.74 1M.13 .67L.61 .67"},
    {L'B', .56f, "M0 .5L.28 .5A.28 .25 .24 .25 90 -90L0 0L0 1L.3 1A.3 .75 .27 .25 90 -90"},
    {L'C', .68f, "A.38 .5 .38 .5 -45 -315"},
    {L'D', .64f, "M0 0L.24 0A.24 .5 .4 .5 -90 90L0 1L0 0"},
    {L'E', .5f, "M.5 0L0 0L0 1L.5 1M0 .49L.43 .49"},
    {L'F', .5f, "M.5 0L0 0L0 1M0 .5L.42 .5"},
    {L'G', .74f, "A.38 .5 .38 .5 -45 -360L.44 .5"},
    {L'H', .6f, "M0 0L0 1M.6 0L.6 1M0 .5L.6 .5"},
    {L'I', 0, "M0 0L0 1"},
    {L'J', .44f, "M.44 0L.44 .72A.22 .72 .22 .28 0 170"},
    {L'K', .58f, "M0 0L0 1M.55 0L0 .6M.2 .4L.58 1"},
    {L'L', .46f, "M0 0L0 1L.46 1"},
    {L'M', .8f, "M0 1L0 0L.4 .66L.8 0L.8 1"},
    {L'N', .62f, "M0 1L0 0L.62 1L.62 0"},
    {L'O', .76f, "A.38 .5 .38 .5 0 360"},
    {L'P', .56f, "M0 1L0 0L.3 0A.3 .28 .26 .28 -90 90L0 .56"},
    {L'Q', .76f, "A.38 .5 .38 .5 0 360M.48 .7L.76 1.02"},
    {L'R', .58f, "M0 1L0 0L.3 0A.3 .27 .26 .27 -90 90L0 .54M.3 .54L.58 1"},
    {L'S', .54f, "A.27 .26 .25 .26 -30 -270A.27 .76 .27 .24 -90 155"},
    {L'T', .6f, "M0 0L.6 0M.3 0L.3 1"},
    {L'U', .6f, "M0 0L0 .66A.3 .66 .3 .34 180 0L.6 0"},
    {L'V', .7f, "M0 0L.35 1L.7 0"},
    {L'W', 1, "M0 0L.25 1L.5 .14L.75 1L1 0"},
    {L'X', .64f, "M0 0L.64 1M.64 0L0 1"},
    {L'Y', .66f, "M0 0L.33 .53L.66 0M.33 .53L.33 1"},
    {L'Z', .56f, "M0 0L.56 0L0 1L.56 1"},
    {L'0', .58f, "A.29 .5 .29 .5 0 360"},
    {L'1', .24f, "M0 .2L.24 0L.24 1"},
    {L'2', .54f, "A.27 .28 .26 .28 -170 35L0 1L.54 1"},
    {L'3', .54f, "A.26 .25 .24 .25 -150 90A.26 .75 .28 .25 -90 150"},
    {L'4', .6f, "M.45 1L.45 0L0 .7L.6 .7"},
    {L'5', .54f, "M.48 0L.06 0L.03 .46A.25 .69 .28 .31 -125 145"},
    {L'6', .56f, "A.28 .69 .28 .31 0 360M.44 0L.06 .52"},
    {L'7', .54f, "M0 0L.54 0L.18 1"},
    {L'8', .54f, "A.27 .25 .23 .25 0 360A.27 .75 .27 .25 0 360"},
    {L'9', .56f, "A.28 .31 .28 .31 0 360M.12 1L.5 .48"},
    {L'-', .36f, "M0 .52L.36 .52"},
    {L'+', .5f, "M0 .52L.5 .52M.25 .27L.25 .77"},
    {L'*', .44f, "M.22 .1L.22 .6M0 .22L.44 .48M.44 .22L0 .48"},
    {L'=', .46f, "M0 .36L.46 .36M0 .68L.46 .68"},
    {L'.', 0, "M0 1L.01 1"},
    {L',', .1f, "M.08 .95L0 1.18"},
    {L';', .1f, "M.06 .4L.07 .4M.08 .95L0 1.18"},
    {L':', 0, "M0 .35L.01 .35M0 .9L.01 .9"},
    {L'/', .42f, "M0 1L.42 0"},
    {L'\\', .42f, "M0 0L.42 1"},
    {L'\'', 0, "M0 0L0 .24"},
    {L'"', .2f, "M0 0L0 .24M.2 0L.2 .24"},
    {L'`', .16f, "M0 0L.16 .22"},
    {L'[', .22f, "M.22 -.05L0 -.05L0 1.05L.22 1.05"},
    {L']', .22f, "M0 -.05L.22 -.05L.22 1.05L0 1.05"},
    {L'<', .44f, "M.44 .2L0 .52L.44 .84"},
    {L'>', .44f, "M0 .2L.44 .52L0 .84"},
    {L' ', .1f, ""},
};
constexpr Letter kUnknown{L'?', .5f, "A.25 .26 .24 .26 -170 60L.25 .7M.25 1L.26 1"};

const Letter& Find(wchar_t c) {
    if (c >= L'a' && c <= L'z') c = wchar_t(c - 32);
    for (const Letter& l : kLetters)
        if (l.c == c) return l;
    return kUnknown;
}

constexpr float kThick = 0.17f, kGap = 0.17f;  // of the letters' height: a stroke, and the space between two letters

float TextWidth(const std::wstring& s) {
    float w = kThick;
    for (size_t i = 0; i < s.size(); i++) w += Find(s[i]).width + (i ? kThick + kGap : 0);
    return s.empty() ? 0 : w;
}

void DrawLetter(Canvas& c, const Letter& l, P at, float size, const Colour& colour, float thick) {
    std::vector<std::pair<P, P>> lines;
    P pen{};
    bool down = false;
    auto to = [&](P p) {
        if (down) lines.push_back({pen, p});
        pen = p;
        down = true;
    };
    for (const char* s = l.strokes; *s;) {
        char kind = *s++;
        float v[6];
        int n = kind == 'A' ? 6 : 2;
        for (int i = 0; i < n; i++) {
            char* end;
            v[i] = std::strtof(s, &end);
            s = end;
        }
        if (kind == 'M') down = false;
        if (kind != 'A') to({at.x + v[0] * size, at.y + v[1] * size});
        else {
            // an arc goes on from the pen, but a full circle, and the first stroke, start afresh
            if (std::abs(v[5] - v[4]) >= 360) down = false;
            for (int i = 0; i <= 20; i++) {
                float a = (v[4] + (v[5] - v[4]) * float(i) / 20) * kPi / 180;
                to({at.x + (v[0] + v[2] * std::cos(a)) * size, at.y + (v[1] + v[3] * std::sin(a)) * size});
            }
        }
    }
    float t = thick * size / 2;
    c.Fill({at.x - t - .05f * size, at.y - t - .06f * size, at.x + l.width * size + t + .05f * size, at.y + 1.2f * size + t},
           [&](P p) {
               float d = 1e9f;
               for (const auto& [a, b] : lines) d = std::min(d, Segment(p, a, b));
               return d - t;
           }, colour);
}

void Text(Canvas& c, const std::wstring& s, P middle, float size, const Colour& colour, float thick = kThick) {
    float x = middle.x - TextWidth(s) * size / 2 + kThick * size / 2;
    for (wchar_t ch : s) {
        const Letter& l = Find(ch);
        DrawLetter(c, l, {x, middle.y - size / 2}, size, colour, thick);
        x += (l.width + kThick + kGap) * size;
    }
}

// ---- parts

// dark, a little lighter at the top, with a thin rim: every button and key looks like this
template <class Distance>
void Cap(Canvas& c, Box b, Distance d, float rim = 0.035f, float lip = 0) {
    c.Fill(b, d, kRim);
    c.Fill(b, [&](P p) { return d(p) + rim; }, kBody);
    if (lip > 0) {  // a key's top face
        c.Fill(b, [&](P p) { return std::max(d(p) + rim, d({p.x, p.y + lip}) + rim); }, kBodyTop);
    } else {
        c.Fill(b, [&](P p) { return d(p) + rim; }, [&](P p) {
            Colour k = kBodyTop;
            k.a = std::clamp(1 - (p.y - b.t) / (b.b - b.t) * 1.5f, 0.0f, 1.0f);
            return k;
        });
    }
}

constexpr P kMiddle{0.5f, 0.5f};
constexpr float kRound = 0.47f;

void RoundCap(Canvas& c) {
    Cap(c, {0, 0, 1, 1}, [](P p) { return Circle(p, kMiddle, kRound); });
}

void Symbol(Canvas& c, int face, const Colour& colour) {
    constexpr const wchar_t* kNames[] = {L"A", L"B", L"X", L"Y"};
    constexpr float kLine = 0.085f;
    if (face < 4) {
        Text(c, kNames[face], {.5f, .5f}, .46f, colour, .22f);
    } else if (face == 4) {
        c.Line({.33f, .33f}, {.67f, .67f}, kLine, colour);
        c.Line({.67f, .33f}, {.33f, .67f}, kLine, colour);
    } else if (face == 5) {
        c.Hoop(kMiddle, .2f, kLine, colour);
    } else if (face == 6) {
        Box b{.31f, .31f, .69f, .69f};
        c.Fill({.2f, .2f, .8f, .8f}, [&](P p) { return std::abs(Rounded(p, b, .02f)) - kLine / 2; }, colour);
    } else {
        std::vector<P> v{{.5f, .27f}, {.72f, .63f}, {.28f, .63f}};
        c.Fill({.15f, .15f, .85f, .85f}, [&](P p) { return std::abs(Polygon(p, v)) - kLine / 2; }, colour);
    }
}

void Face(Canvas& c, int face, bool lit) {
    const Colour& k = kFace[face];
    if (!lit) {
        RoundCap(c);
        Symbol(c, face, k);
        return;
    }
    auto towards = [](const Colour& a, float t) { return Colour{a.r + (1 - a.r) * t, a.g + (1 - a.g) * t, a.b + (1 - a.b) * t}; };
    c.Dot(kMiddle, kRound, kInk);
    c.Dot(kMiddle, kRound - .05f, towards(k, .35f));
    Symbol(c, face, kBody);
}

void Shoulder(Canvas& c, const wchar_t* name, bool left) {
    Box b{.03f, .15f, 1.42f, .85f};
    float big = .34f, small = .16f;
    Cap(c, b, [&](P p) { return left ? Rounded(p, b, big, small, small, small) : Rounded(p, b, small, big, small, small); });
    Text(c, name, {(b.l + b.r) / 2, .5f}, .36f, kInk, .19f);
}

void Trigger(Canvas& c, const wchar_t* name, bool left) {
    Box b{.05f, .04f, 1.05f, .96f};
    float big = .46f, small = .15f;
    Cap(c, b, [&](P p) { return left ? Rounded(p, b, big, small, .22f, .22f) : Rounded(p, b, small, big, .22f, .22f); });
    Text(c, name, {(b.l + b.r) / 2, .56f}, .36f, kInk, .19f);
}

void MenuLines(Canvas& c, P m, float half, float step, float thick) {
    for (int i = -1; i <= 1; i++) c.Line({m.x - half, m.y + step * float(i)}, {m.x + half, m.y + step * float(i)}, thick, kInk);
}

void Windows(Canvas& c, P m, float s, float thick) {
    Box back{m.x - s * 1.25f, m.y - s * 1.1f, m.x + s * .45f, m.y + s * .4f};
    Box front{m.x - s * .45f, m.y - s * .4f, m.x + s * 1.25f, m.y + s * 1.1f};
    c.Fill({0, 0, 1, 1}, [&](P p) { return std::abs(Rounded(p, back, thick)) - thick / 2; }, kInk);
    c.Fill({0, 0, 1, 1}, [&](P p) { return Rounded(p, front, thick) - thick / 2; }, kBody);
    c.Fill({0, 0, 1, 1}, [&](P p) { return std::abs(Rounded(p, front, thick)) - thick / 2; }, kInk);
}

void Arrow(Canvas& c, P tip, int way, float size, const Colour& colour) {  // up down left right
    float dx = way == 2 ? -1.0f : way == 3 ? 1.0f : 0, dy = way == 0 ? -1.0f : way == 1 ? 1.0f : 0;
    P base{tip.x - dx * size, tip.y - dy * size};
    c.Triangle(tip, {base.x + dy * size, base.y + dx * size}, {base.x - dy * size, base.y - dx * size}, size * .12f, colour);
}

void StickPicture(Canvas& c, const wchar_t* name, bool click) {
    if (click) {  // pressed in
        Cap(c, {0, 0, 1, 1}, [](P p) { return Circle(p, {.5f, .55f}, .42f); });
        c.Hoop({.5f, .55f}, .33f, .025f, kShade);
        Text(c, name, {.5f, .6f}, name[1] ? .28f : .34f, kInk, .19f);
        // an arrow down onto it, cut free from the rim
        c.Triangle({.5f, .3f}, {.33f, .06f}, {.67f, .06f}, .055f, kBody);
        c.Triangle({.5f, .27f}, {.36f, .07f}, {.64f, .07f}, .02f, kInk);
        return;
    }
    Cap(c, {0, 0, 1, 1}, [](P p) { return Circle(p, kMiddle, .3f); });
    Text(c, name, kMiddle, .28f, kInk, .19f);
    for (int way = 0; way < 4; way++) {
        P tip{way == 2 ? .02f : way == 3 ? .98f : .5f, way == 0 ? .02f : way == 1 ? .98f : .5f};
        Arrow(c, tip, way, .125f, kBody);
        P in{tip.x + (.5f - tip.x) * .06f, tip.y + (.5f - tip.y) * .06f};
        Arrow(c, in, way, .095f, kInk);
    }
}

float Cross(P p, P m, float reach, float arm, float r) {
    return std::min(Rounded(p, {m.x - arm, m.y - reach, m.x + arm, m.y + reach}, r),
                    Rounded(p, {m.x - reach, m.y - arm, m.x + reach, m.y + arm}, r));
}

void DpadPicture(Canvas& c, int way, bool split) {
    constexpr float kReach = .47f, kArm = .175f;
    if (split) {  // four keys apart from each other
        for (int i = 0; i < 4; i++) {
            P tip{i == 2 ? .33f : i == 3 ? .67f : .5f, i == 0 ? .33f : i == 1 ? .67f : .5f};
            float o = i == 0 || i == 2 ? .02f : .98f;
            std::vector<P> v;
            if (i < 2) v = {{.5f - kArm + .04f, o}, {.5f + kArm - .04f, o}, {.5f + kArm - .04f, tip.y}, {.5f, i ? .57f : .43f}, {.5f - kArm + .04f, tip.y}};
            else v = {{o, .5f - kArm + .04f}, {o, .5f + kArm - .04f}, {tip.x, .5f + kArm - .04f}, {i == 3 ? .57f : .43f, .5f}, {tip.x, .5f - kArm + .04f}};
            auto d = [&](P p) { return Polygon(p, v) - .02f; };
            bool on = way == i || way == 4;
            c.Fill({0, 0, 1, 1}, d, kRim);
            c.Fill({0, 0, 1, 1}, [&](P p) { return d(p) + .032f; }, way == i ? kInk : kBody);
            if (on && way == 4) Arrow(c, {i == 2 ? .1f : i == 3 ? .9f : .5f, i == 0 ? .1f : i == 1 ? .9f : .5f}, i, .075f, kInk);
        }
        return;
    }
    Cap(c, {0, 0, 1, 1}, [&](P p) { return Cross(p, kMiddle, kReach, kArm, .05f); });
    for (int i = 0; i < 4; i++) {
        if (way < 4 && way != i) continue;
        if (way == i) {
            Box b = i == 0 ? Box{.5f - kArm, .03f, .5f + kArm, .36f} : i == 1 ? Box{.5f - kArm, .64f, .5f + kArm, .97f}
                  : i == 2 ? Box{.03f, .5f - kArm, .36f, .5f + kArm} : Box{.64f, .5f - kArm, .97f, .5f + kArm};
            c.Fill(b, [&](P p) { return Rounded(p, b, .05f); }, kInk);
        } else {
            Arrow(c, {i == 2 ? .1f : i == 3 ? .9f : .5f, i == 0 ? .1f : i == 1 ? .9f : .5f}, i, .09f, kInk);
        }
    }
}

// ---- keyboard and mouse

constexpr float kKeyText = .36f, kKeyPad = .42f, kKeyTop = .05f, kKeyBottom = .95f;

float KeyShape(const std::wstring& label) {
    if (label.size() == 1) return .98f;
    return std::clamp(TextWidth(label) * kKeyText + kKeyPad, .98f, 3.6f);
}

void KeyCap(Canvas& c, float left, float width) {
    Box b{left + .03f, kKeyTop, left + width - .03f, kKeyBottom};
    Cap(c, b, [&](P p) { return Rounded(p, b, .17f); }, .035f, .1f);
}

void KeyPicture(Canvas& c, const std::wstring& label, float left, float width) {
    KeyCap(c, left, width);
    if (label.size() == 1 && label[0] <= kArrowRight) {
        int way = label[0] - kArrowUp;
        float dx = way == 2 ? -1.0f : way == 3 ? 1.0f : 0, dy = way == 0 ? -1.0f : way == 1 ? 1.0f : 0;
        P m{left + width / 2, .46f};
        c.Line({m.x - dx * .2f, m.y - dy * .2f}, {m.x + dx * .1f, m.y + dy * .1f}, .08f, kInk);
        Arrow(c, {m.x + dx * .22f, m.y + dy * .22f}, way, .17f, kInk);
        return;
    }
    float size = std::min(label.size() == 1 ? .42f : kKeyText, (width - .2f) / std::max(TextWidth(label), .1f));
    Text(c, label, {left + width / 2, .46f}, size, kInk, .18f);
}

void MousePicture(Canvas& c, uint32_t which) {
    Box b{.12f, .03f, .78f, .97f};
    float cx = (b.l + b.r) / 2, split = .42f;
    auto body = [&](P p) { return Rounded(p, b, .33f); };
    Cap(c, b, body);
    auto inner = [&](P p) { return body(p) + .06f; };
    if (which == MouseLeft || which == MouseRight)
        c.Fill(b, [&](P p) {
            float side = which == MouseLeft ? p.x - cx + .025f : cx + .025f - p.x;
            return std::max({inner(p), side, p.y - split + .02f});
        }, kInk);
    c.Line({b.l + .04f, split}, {b.r - .04f, split}, .025f, kRim);
    c.Line({cx, b.t + .03f}, {cx, split}, .025f, kRim);
    Box wheel{cx - .06f, .13f, cx + .06f, .34f};
    c.Fill({wheel.l - .03f, wheel.t - .03f, wheel.r + .03f, wheel.b + .03f}, [&](P p) { return Rounded(p, wheel, .06f) - .03f; }, kBody);
    c.Fill(wheel, [&](P p) { return Rounded(p, wheel, .06f); }, which == MouseMiddle ? kInk : kRim);
    if (which == MouseMove) {
        Arrow(c, {b.l + .1f, .68f}, 2, .08f, kInk);
        Arrow(c, {b.r - .1f, .68f}, 3, .08f, kInk);
        Arrow(c, {cx, .51f}, 0, .08f, kInk);
        Arrow(c, {cx, .88f}, 1, .08f, kInk);
    }
}

// ---- the controller in the tutorial films

// the right half's outline, from the middle of the top down and around, in the film's own pixels from the controller's
// middle line; it has to cover the controller the film shows
const std::vector<P>& Outline() {
    static const std::vector<P> outline = [] {
        constexpr P k[] = {{0, 324}, {18, 323}, {34, 319}, {47, 316}, {62, 318}, {78, 323}, {93, 331}, {104, 341}, {111, 354},
                           {118, 375}, {126, 402}, {132, 430}, {136, 456}, {136, 480}, {131, 499}, {122, 513}, {111, 519},
                           {99, 515}, {87, 503}, {76, 487}, {66, 473}, {54, 465}, {36, 461}, {18, 459}, {0, 459}};
        std::vector<P> v;
        int n = int(std::size(k));
        auto at = [&](int i) { return i < 0 ? P{-k[-i].x, k[-i].y} : i >= n ? P{-k[2 * n - 2 - i].x, k[2 * n - 2 - i].y} : k[i]; };
        for (int i = 0; i + 1 < n; i++)
            for (int s = 0; s < 8; s++) {  // Catmull-Rom
                P a = at(i - 1), b = at(i), c = at(i + 1), d = at(i + 2);
                float t = float(s) / 8;
                auto f = [&](float q, float w, float e, float r) {
                    return w + t * (e - q + t * (2 * q - 5 * w + 4 * e - r + t * (3 * (w - e) + r - q))) / 2;
                };
                v.push_back({f(a.x, b.x, c.x, d.x), f(a.y, b.y, c.y, d.y)});
            }
        v.push_back(k[n - 1]);
        // close it far to the left, so the middle line is no edge
        v.push_back({-60, 459});
        v.push_back({-60, 324});
        return v;
    }();
    return outline;
}

constexpr float kBodyTopY = 310, kBodyHigh = 214, kBodyWide = 142;  // the part of the film's picture BodyHalf covers

void Body(Canvas& c) {
    const std::vector<P>& line = Outline();
    const float k = 1 / kBodyHigh;
    std::vector<P> v;
    for (P p : line) v.push_back({p.x * k, (p.y - kBodyTopY) * k});
    // the distance once a pixel: the outline has many corners
    std::vector<float> d(c.px.size());
    for (uint32_t y = 0; y < c.h; y++)
        for (uint32_t x = 0; x < c.w; x++)
            d[size_t(y) * c.w + x] = Polygon({(float(x) + .5f) * c.sx, (float(y) + .5f) * c.sy}, v) - 2 * k;
    auto far_in = [&](P p) { return d[size_t(p.y / c.sy) * c.w + size_t(p.x / c.sx)]; };
    Box all{0, 0, kBodyWide * k, 1};
    c.Fill(all, far_in, Rgb(0x6A6E76));
    c.Fill(all, [&](P p) { return far_in(p) + 1.6f * k; }, [&](P p) {
        float t = std::clamp(p.y, 0.0f, 1.0f), edge = std::clamp(-far_in(p) / (16 * k), 0.0f, 1.0f);
        float g = (.205f - .075f * t) * (.72f + .28f * edge);
        return Colour{g, g * 1.02f, g * 1.08f};
    });
    // the shoulder buttons' lower edge
    std::vector<P> s;
    for (int i = 0; i <= 16; i++) {
        float t = float(i) / 16, a = (1 - t) * (1 - t), m = 2 * t * (1 - t), e = t * t;
        s.push_back({47 * a + 84 * m + 102 * e, 331 * a + 332 * m + 356 * e});
    }
    c.Fill({40 * k, 0, 112 * k, 60 * k}, [&](P p) {
        P q{p.x / k, p.y / k + kBodyTopY};
        float n = 1e9f;
        for (size_t i = 0; i + 1 < s.size(); i++) n = std::min(n, Segment(q, s[i], s[i + 1]));
        return std::max((n - .7f) * k, far_in(p) + 2 * k);
    }, Rgb(0x0B0C0E));
}

void StickTop(Canvas& c) {
    c.Dot(kMiddle, .49f, Rgb(0x08090A));
    c.Dot(kMiddle, .43f, Rgb(0x565A62));
    c.Dot(kMiddle, .4f, Rgb(0x2A2C31));
    c.Dot(kMiddle, .29f, Rgb(0x1D1F22));
    c.Hoop(kMiddle, .29f, .02f, Rgb(0x43474E));
}

void ClusterDisc(Canvas& c) {
    c.Dot(kMiddle, .5f, Rgb(0x5C6068));
    c.Dot(kMiddle, .475f, Rgb(0x26282C));
}

}  // namespace

float Shape(uint32_t picture, const std::wstring& label) {
    switch (picture) {
        case XboxLB: case XboxRB: case PsL1: case PsR1: return 1.45f;
        case XboxLT: case XboxRT: case PsL2: case PsR2: return 1.1f;
        case PsOptions: return KeyShape(L"OPTIONS") * .9f;
        case PsCreate: return KeyShape(L"CREATE") * .9f;
        case MouseLeft: case MouseRight: case MouseMiddle: case MouseMove: return .9f;
        case BodyHalf: return kBodyWide / kBodyHigh;
        case Touchpad: return 2;
        case SmallLine: return .5f;
        case Keys: return .98f * float(label.size());
        case Key: return KeyShape(label);
        default: return 1;
    }
}

std::vector<uint32_t> Draw(uint32_t picture, uint32_t w, uint32_t h, const std::wstring& label) {
    float shape = Shape(picture, label);
    Canvas c(w, h, shape);
    bool lit = picture < 0x100 && (picture & Lit);
    if (lit) picture &= ~uint32_t(Lit);
    switch (picture) {
        case XboxA: case XboxB: case XboxX: case XboxY: Face(c, int(picture - XboxA), lit); break;
        case PsCross: case PsCircle: case PsSquare: case PsTriangle: Face(c, int(picture - PsCross) + 4, lit); break;
        case XboxUp: case XboxDown: case XboxLeft: case XboxRight: DpadPicture(c, int(picture - XboxUp), false); break;
        case PsUp: case PsDown: case PsLeft: case PsRight: DpadPicture(c, int(picture - PsUp), true); break;
        case Dpad: DpadPicture(c, 4, false); break;
        case XboxLB: Shoulder(c, L"LB", true); break;
        case XboxRB: Shoulder(c, L"RB", false); break;
        case PsL1: Shoulder(c, L"L1", true); break;
        case PsR1: Shoulder(c, L"R1", false); break;
        case XboxLT: Trigger(c, L"LT", true); break;
        case XboxRT: Trigger(c, L"RT", false); break;
        case PsL2: Trigger(c, L"L2", true); break;
        case PsR2: Trigger(c, L"R2", false); break;
        case XboxMenu: case SmallMenu:
            RoundCap(c);
            MenuLines(c, kMiddle, .19f, .145f, .07f);
            break;
        case XboxView: case SmallView:
            RoundCap(c);
            Windows(c, kMiddle, .17f, .06f);
            break;
        case PsOptions: case PsCreate: {
            Box b{.03f, .17f, shape - .03f, .83f};
            Cap(c, b, [&](P p) { return Rounded(p, b, .33f); });
            Text(c, picture == PsOptions ? L"OPTIONS" : L"CREATE", {shape / 2, .5f}, .3f, kInk);
            break;
        }
        case XboxLeftClick: StickPicture(c, L"L", true); break;
        case XboxRightClick: StickPicture(c, L"R", true); break;
        case PsL3: StickPicture(c, L"L3", true); break;
        case PsR3: StickPicture(c, L"R3", true); break;
        case LeftStick: StickPicture(c, L"L", false); break;
        case RightStick: StickPicture(c, L"R", false); break;
        case BodyHalf: Body(c); break;
        case Stick: StickTop(c); break;
        case PlainDpad:
            c.Dot(kMiddle, .49f, Rgb(0x121316));
            Cap(c, {0, 0, 1, 1}, [&](P p) { return Cross(p, kMiddle, .4f, .13f, .04f); });
            break;
        case SmallLine: {
            Box b{.08f, .04f, .42f, .96f};
            Cap(c, b, [&](P p) { return Rounded(p, b, .17f); }, .06f);
            break;
        }
        case Touchpad: {
            Box b{.02f, .03f, 1.98f, .97f};
            c.Fill(b, [&](P p) { return Rounded(p, b, .08f, .08f, .3f, .3f); }, Rgb(0x6A6E76));
            c.Fill(b, [&](P p) { return Rounded(p, b, .08f, .08f, .3f, .3f) + .035f; }, Rgb(0x2B2D32));
            break;
        }
        case Cluster: ClusterDisc(c); break;
        case Ring: c.Hoop(kMiddle, .44f, .09f, kRed); break;
        case WideRing: c.Hoop(kMiddle, .47f, .045f, kRed); break;
        case Key: KeyPicture(c, label, 0, shape); break;
        case Keys:
            for (size_t i = 0; i < label.size(); i++) KeyPicture(c, label.substr(i, 1), .98f * float(i), .98f);
            break;
        case MouseLeft: case MouseRight: case MouseMiddle: case MouseMove: MousePicture(c, picture); break;
        default: break;
    }
    std::vector<uint32_t> out(c.px.size());
    for (size_t i = 0; i < out.size(); i++) {
        Colour p = c.px[i];
        // what is clear keeps the body's colour, so a filtered edge does not go dark or bright
        if (p.a > 1 / 512.0f) p = {p.r / p.a, p.g / p.a, p.b / p.a, p.a};
        else p = {kRim.r, kRim.g, kRim.b, 0};
        auto byte = [](float v) { return uint32_t(std::clamp(v, 0.0f, 1.0f) * 255 + .5f); };
        out[i] = byte(p.a) << 24 | byte(p.r) << 16 | byte(p.g) << 8 | byte(p.b);
    }
    return out;
}

}  // namespace buttonart
