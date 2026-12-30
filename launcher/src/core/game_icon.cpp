#include "core/game_icon.h"

#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iterator>

#include "core/hd_textures.h"
#include "core/launch.h"
#include "kernel/disc.h"

namespace ae::icon {

namespace {

using Microsoft::WRL::ComPtr;

// in the game's media folder
constexpr char kMedia[] = "ODB Data\\ODB MEDIA\\";
constexpr char kCommon[] = "orf\\preload_data_xbox.orf", kLevel[] = "clf\\L00_Master.clf";
constexpr char kBody[] = "nevin.ots", kHead[] = "NevinHead_conversation.ots", kHelmet[] = "Nevin_gun_form_head.ots", kBlade[] = "nevinSwordNormal.ots";
constexpr char kEmblem[] = "NewglowTD.tga";  // the shining sign on his suit
constexpr size_t kMaxFile = 64u << 20;
constexpr size_t kBodyBones = 47;

// goes up when the drawing changes: the icon is then made again
constexpr char kMark[] = "Alter Echo icon 1 ", kDrawn[] = "drawn", kSimple[] = "plain";

template <typename T>
bool Get(const std::string& d, size_t at, T& v) {
    if (at > d.size() || d.size() - at < sizeof(T)) return false;
    std::memcpy(&v, d.data() + at, sizeof(T));
    return true;
}

// ---- numbers

constexpr float kPi = 3.14159265f;

Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec operator*(Vec a, float s) { return {a.x * s, a.y * s, a.z * s}; }
Vec operator*(Vec a, Vec b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
float Dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec Unit(Vec a) { return a * (1 / std::max(std::sqrt(Dot(a, a)), 1e-6f)); }
float Clamp(float v) { return std::clamp(v, 0.0f, 1.0f); }
bool Sane(float v) { return std::isfinite(v) && std::abs(v) < 1e4f; }
bool Sane(Vec v) { return Sane(v.x) && Sane(v.y) && Sane(v.z); }

struct Turn {
    Vec x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};  // rows
    Vec operator*(Vec v) const { return {Dot(x, v), Dot(y, v), Dot(z, v)}; }
    Turn operator*(const Turn& b) const {
        auto row = [&](Vec r) { return b.x * r.x + b.y * r.y + b.z * r.z; };
        return {row(x), row(y), row(z)};
    }
};
Turn AboutX(float degrees) {
    float c = std::cos(degrees * kPi / 180), s = std::sin(degrees * kPi / 180);
    return {{1, 0, 0}, {0, c, -s}, {0, s, c}};
}
Turn AboutY(float degrees) {
    float c = std::cos(degrees * kPi / 180), s = std::sin(degrees * kPi / 180);
    return {{c, 0, s}, {0, 1, 0}, {-s, 0, c}};
}
Turn AboutZ(float degrees) {
    float c = std::cos(degrees * kPi / 180), s = std::sin(degrees * kPi / 180);
    return {{c, -s, 0}, {s, c, 0}, {0, 0, 1}};
}

// ---- reading

// the joints: how many, then for each its place, parent, children, and the vertices it moves
bool ReadBones(const std::string& d, size_t at, std::vector<Model::Bone>& out) {
    uint32_t count;
    if (!Get(d, at, count) || !count || count > 128) return false;
    at += 4;
    for (uint32_t i = 0; i < count; i++) {
        Model::Bone b;
        int32_t parent;
        uint32_t children, moved;
        if (!Get(d, at, b.at) || !Get(d, at + 12, parent) || !Get(d, at + 16, children) || children > count) return false;
        at += 20 + size_t(children) * 4;
        if (!Get(d, at, moved) || moved > 65536) return false;
        at += 4 + size_t(moved) * 24;
        if (!Sane(b.at) || parent < -1 || parent >= int(i)) return false;
        b.parent = parent;
        out.push_back(b);
    }
    return true;
}

bool ReadSome(const source::Check& good, const char* name, std::string& out, std::string& error) {
    out.clear();
    if (good.iso) {
        kernel::Disc disc;
        if (!disc.Open(good.path, error)) return false;
        const auto* e = disc.Find(std::string(kMedia) + name);
        std::vector<uint8_t> bytes;
        if (e && !e->dir && e->size <= kMaxFile && disc.Load(std::string(kMedia) + name, bytes)) out.assign(bytes.begin(), bytes.end());
    } else {
        std::error_code ec;
        fs::path p = good.path / kMedia / name;
        if (auto size = fs::file_size(p, ec); !ec && size <= kMaxFile) ReadFile(p, out);
    }
    if (!out.empty()) return true;
    error = std::string(name) + " could not be read from your copy of the game.";
    return false;
}

// ---- drawing: everything is drawn large, light as numbers from 0 to 1, colours already multiplied by their cover

struct Canvas {
    explicit Canvas(int size) : n(size), c(size_t(size) * size), a(size_t(size) * size) {}
    int n;
    std::vector<Vec> c;
    std::vector<float> a;
    void Over(size_t i, Vec colour, float cover) {
        cover = Clamp(cover);
        c[i] = Vec{Clamp(colour.x), Clamp(colour.y), Clamp(colour.z)} * cover + c[i] * (1 - cover);
        a[i] = cover + a[i] * (1 - cover);
    }
    // adds light, and enough cover to be seen on a white desktop
    void Light(size_t i, Vec colour, float s) {
        s = Clamp(s);
        auto add = [&](float d, float l) { return 1 - (1 - Clamp(d)) * (1 - Clamp(l) * s); };
        c[i] = {add(c[i].x, colour.x), add(c[i].y, colour.y), add(c[i].z, colour.z)};
        a[i] += (1 - a[i]) * s;
    }
};

template <typename F>
void Each(int n, F f) {  // f(where in the picture's list, x, y), x and y from 0 to 1
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) f(size_t(y) * n + x, (x + 0.5f) / n, (y + 0.5f) / n);
}

// near enough a Gaussian: three times the mean of what is around, along each axis
std::vector<float> Blur(std::vector<float> v, int n, float size) {
    int r = std::max(1, int(size * n / 1.7f));
    std::vector<float> line(static_cast<size_t>(n));
    for (int pass = 0; pass < 6; pass++) {
        size_t step = pass % 2 ? size_t(n) : 1, next = pass % 2 ? 1 : size_t(n);
        for (int k = 0; k < n; k++) {
            float* p = &v[size_t(k) * next];
            double sum = 0;
            for (int i = 0; i < std::min(r, n); i++) sum += p[size_t(i) * step];
            for (int i = 0; i < n; i++) {
                if (i + r < n) sum += p[size_t(i + r) * step];
                if (i - r - 1 >= 0) sum -= p[size_t(i - r - 1) * step];
                line[size_t(i)] = float(sum / (2 * r + 1));
            }
            for (int i = 0; i < n; i++) p[size_t(i) * step] = line[size_t(i)];
        }
    }
    return v;
}

// between the four nearest points; the picture repeats
Vec Sample(const Picture& p, float u, float v) {
    float x = u * p.width - 0.5f, y = v * p.height - 0.5f, fx = x - std::floor(x), fy = y - std::floor(y);
    auto wrap = [](float f, int n) {
        int i = int(std::fmod(std::floor(f), float(n)));
        return i < 0 ? i + n : i;
    };
    int x0 = wrap(x, p.width), y0 = wrap(y, p.height);
    Vec out;
    for (int k = 0; k < 4; k++) {
        uint32_t c = p.px[size_t((y0 + k / 2) % p.height) * p.width + (x0 + k % 2) % p.width];
        float w = (k % 2 ? fx : 1 - fx) * (k / 2 ? fy : 1 - fy) / 255;
        out = out + Vec{float(c & 255), float(c >> 8 & 255), float(c >> 16 & 255)} * w;
    }
    return out;
}

// the emblem is 64 pixels wide: a curve through its points (Catmull-Rom) keeps its lines clean when it fills the disc
float SampleSmooth(const Picture& p, float u, float v) {
    float x = u * p.width - 0.5f, y = v * p.height - 0.5f, sum = 0;
    int x0 = int(std::floor(x)), y0 = int(std::floor(y));
    auto weight = [](float d) { return d = std::abs(d), d < 1 ? 1.5f * d * d * d - 2.5f * d * d + 1 : d < 2 ? -0.5f * d * d * d + 2.5f * d * d - 4 * d + 2 : 0; };
    for (int j = y0 - 1; j <= y0 + 2; j++)
        for (int i = x0 - 1; i <= x0 + 2; i++) {
            uint32_t c = p.px[size_t(std::clamp(j, 0, p.height - 1)) * p.width + std::clamp(i, 0, p.width - 1)];
            sum += (float(c & 255) * 0.3f + float(c >> 8 & 255) * 0.7f) / 255 * weight(i - x) * weight(j - y);
        }
    return Clamp(sum);
}

// what a model looks like from the camera, before light
enum Kind : uint8_t { kNothing, kSuit, kFace, kMask };
struct Scene {
    explicit Scene(int size) : n(size), depth(size_t(size) * size, 1e9f), cover(depth.size()), colour(depth.size()), normal(depth.size()), glow(depth.size()), kind(depth.size()) {}
    int n;
    std::vector<float> depth, cover;
    std::vector<Vec> colour, normal, glow;
    std::vector<uint8_t> kind;
};
struct Camera {
    Turn turn;
    Vec middle;  // of the model, which lands on x, y
    float scale = 1, distance = 200, x = 0, y = 0;  // points a unit
};
using Pose = std::vector<Turn>;
struct Place {  // of a model without bones: its size and where it goes
    float size = 1;
    Vec at;
    // With a torn edge only what is right of it is drawn, and it glows there. So wide is the glow, 0: no edge
    float edge = 0, glow = 0;
    float Right(Vec p) const { return p.x - edge - 0.33f * std::sin(p.y * 1.7f + 0.4f) - 0.21f * std::sin(p.y * 4.3f) - 0.12f * std::sin(p.y * 9.1f); }
};

void DrawModel(const Model& m, const Pose& pose, const Place& place, const Camera& cam, Kind kind, Scene& s) {
    std::vector<Turn> turns;
    std::vector<Vec> places;
    for (size_t i = 0; i < m.bones.size(); i++) {
        const Model::Bone& b = m.bones[i];
        Turn own = i < pose.size() ? pose[i] : Turn{};
        turns.push_back(b.parent < 0 ? own : turns[size_t(b.parent)] * own);
        places.push_back(b.parent < 0 ? b.at : places[size_t(b.parent)] + turns[size_t(b.parent)] * b.at);
    }
    // the solid parts first, then the ones that shine on them
    for (bool shines : {false, true})
        for (const Model::Part& part : m.parts) {
            const std::string& material = m.materials[part.material];
            if ((material == kEmblem) != shines) continue;
            // sheets of light that the game lays over eyes, face, suit and helmet
            if (material == "Newglow.tga" || material == "NewGlowOVER.tga" || material == "Nevin_Overlay.tga" || material == "AranaEyesoverlay.tga" ||
                material == "MISSING.tga")
                continue;
            const Picture& picture = m.pictures[part.material];
            for (uint32_t t = 0; t < part.triangles; t++) {
                Vec at[3], placed[3], normal[3];
                float x[3], y[3], u[3], v[3];
                bool good = true;
                for (int k = 0; k < 3; k++) {
                    const Model::Vertex& from = m.vertices[m.indices[part.first + size_t(t) * 3 + k]];
                    Vec p, q;
                    if (m.bones.empty()) {
                        p = from.at[0] * place.size + place.at;
                        q = from.normal;
                    } else {
                        for (int i = 0; i < 3; i++) {
                            if (from.weight[i] <= 0) continue;
                            size_t bone = part.bones[std::min(size_t(from.slot[i]), part.bones.size() - 1)];
                            p = p + (turns[bone] * from.at[i] + places[bone]) * from.weight[i];
                            q = q + turns[bone] * from.normal * from.weight[i];
                        }
                    }
                    placed[k] = p;
                    p = cam.turn * (p - cam.middle);
                    good = good && Sane(p) && p.z < cam.distance * 0.9f;
                    float near_by = cam.scale * cam.distance / std::max(cam.distance - p.z, 1.0f);
                    at[k] = p;
                    normal[k] = cam.turn * q;
                    x[k] = cam.x + p.x * near_by;
                    y[k] = cam.y - p.y * near_by;
                    u[k] = from.u;
                    v[k] = from.v;
                    good = good && std::abs(x[k]) < 1e6f && std::abs(y[k]) < 1e6f;
                }
                float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
                if (!good || std::abs(area) < 1e-6f) continue;
                int left = std::max(0, int(std::min({x[0], x[1], x[2]}))), right = std::min(s.n, int(std::max({x[0], x[1], x[2]})) + 2);
                int top = std::max(0, int(std::min({y[0], y[1], y[2]}))), bottom = std::min(s.n, int(std::max({y[0], y[1], y[2]})) + 2);
                for (int py = top; py < bottom; py++)
                    for (int px = left; px < right; px++) {
                        float dx = px + 0.5f - x[0], dy = py + 0.5f - y[0], w[3];
                        w[1] = (dx * (y[2] - y[0]) - (x[2] - x[0]) * dy) / area;
                        w[2] = ((x[1] - x[0]) * dy - dx * (y[1] - y[0])) / area;
                        w[0] = 1 - w[1] - w[2];
                        if (w[0] < 0 || w[1] < 0 || w[2] < 0) continue;
                        size_t i = size_t(py) * s.n + px;
                        float depth = -(at[0].z * w[0] + at[1].z * w[1] + at[2].z * w[2]);
                        if (depth >= s.depth[i] + (shines ? 0.05f : 0)) continue;
                        float right = place.glow > 0 ? place.Right(placed[0] * w[0] + placed[1] * w[1] + placed[2] * w[2]) : 1;
                        if (right <= 0) continue;
                        Vec c = Sample(picture, u[0] * w[0] + u[1] * w[1] + u[2] * w[2], v[0] * w[0] + v[1] * w[1] + v[2] * w[2]);
                        if (shines) {
                            s.glow[i] = {std::max(s.glow[i].x, c.x), std::max(s.glow[i].y, c.y), std::max(s.glow[i].z, c.z)};
                            continue;
                        }
                        s.depth[i] = depth;
                        s.cover[i] = 1;
                        s.colour[i] = c;
                        s.normal[i] = Unit(normal[0] * w[0] + normal[1] * w[1] + normal[2] * w[2]);
                        s.kind[i] = kind;
                        s.glow[i] = place.glow > 0 ? Vec{0.75f, 0.75f, 1.6f} * std::exp(-right * right / (place.glow * place.glow)) : Vec{};
                    }
            }
        }
}

struct Lamp {
    Vec key{-0.55f, 0.5f, 0.62f}, key_colour{1, 0.93f, 0.85f}, around{0.27f, 0.25f, 0.40f};
    float warm = 0.8f, violet = 1.7f, shine = 0.35f, gain = 1;
};
// a warm light from the upper left, a violet one behind him from the right
Vec Lit(const Scene& s, size_t i, const Lamp& lamp) {
    Vec n = s.normal[i], key = Unit(lamp.key), half = Unit(key + Vec{0, 0, 1});
    Vec c = s.colour[i] * (lamp.around + lamp.key_colour * Clamp(Dot(n, key))) * lamp.gain;
    c = c + (Vec{0.3f, 0.3f, 0.3f} + s.colour[i]) * (lamp.shine * std::pow(Clamp(Dot(n, half)), 24.0f));
    float edge = std::pow(1 - Clamp(n.z), 2.2f);
    c = c + Vec{1, 0.5f, 0.15f} * (lamp.warm * edge * Clamp(-n.x));
    return c + Vec{0.6f, 0.32f, 1} * (lamp.violet * edge * Clamp(n.x * 0.944f + n.y * 0.330f));
}
Vec Contrast(Vec c) {
    auto f = [](float v) { return v = Clamp(v), v * v * (3 - 2 * v) * 0.45f + v * 0.55f; };
    return {f(c.x), f(c.y), f(c.z)};
}

// a thin dark line around a shape, which keeps it apart from any background
void Outline(Canvas& to, const std::vector<float>& cover, float width) {
    std::vector<float> soft = Blur(cover, to.n, width);
    for (size_t i = 0; i < soft.size(); i++) to.Over(i, {0.03f, 0.02f, 0.07f}, Clamp(soft[i] * 2.6f) * 0.9f);
}

struct Design {
    int canvas = 0;
    float x = 0.5f, y = 0, radius = 0, ring = 0;                 // of the disc
    float yaw = 0, pitch = 0, scale = 0, look_at = 0, look_y = 0;  // the camera: which height of him lands where
    float outline = 0, emblem = 0, sign = 0;  // the emblem on him and the large one behind him
    float edge = 0, edge_glow = 0, stone = 0, mask = 0;  // the helmet: where it ends, and how bright its stones and metal are
    bool blade = false;
    Vec inner, outer;
    Lamp lamp;
};

void DrawBlade(const Art& art, Canvas& to) {
    // it lies along z in its file; the wide side is turned to the front and the point to the upper right
    Scene s(to.n);
    float n = float(to.n);
    DrawModel(art.blade, {}, {}, {AboutZ(-42.5f) * AboutX(-90), {}, 1.30f * n / 64, 300, 0.502f * n, 0.502f * n}, kSuit, s);
    std::vector<float> hot(s.cover.size());
    for (size_t i = 0; i < hot.size(); i++) hot[i] = Clamp(s.colour[i].x - s.colour[i].y * 1.15f);
    std::vector<float> lit(hot.size());
    for (size_t i = 0; i < hot.size(); i++) lit[i] = s.cover[i] * Clamp(hot[i] * 4);
    std::vector<float> wide = Blur(lit, to.n, 0.035f), tight = Blur(lit, to.n, 0.012f);
    for (size_t i = 0; i < hot.size(); i++) {
        to.Light(i, {0.6f, 0.15f, 1}, wide[i] * 1.5f);
        to.Light(i, {0.8f, 0.5f, 1}, tight[i]);
    }
    Outline(to, s.cover, 0.007f);
    Lamp lamp;
    lamp.gain = 1.2f;
    for (size_t i = 0; i < hot.size(); i++)
        if (s.cover[i] > 0) to.Over(i, Lit(s, i, lamp) + Vec{1, 0.45f, 1.6f} * hot[i], s.cover[i]);
}

constexpr float kFree = 0.1f;  // so far above the disc's middle he starts to stand before the ring instead of behind it

// a round golden bar, lit like him; front: only the part that passes before him
void DrawRing(Canvas& to, const Design& d, bool front) {
    Vec key = Unit({-0.5f, -0.65f, 0.6f}), half = Unit(key + Vec{0, 0, 1});
    float n = float(to.n);
    Each(to.n, [&](size_t i, float x, float y) {
        float part = front ? Clamp((y - d.y + kFree) * 40) : 1, dx = x - d.x, dy = y - d.y, q = std::hypot(dx, dy), off = q - d.radius;
        if (part <= 0 || std::abs(off) > d.ring) return;
        float gold = Clamp((d.ring * 0.46f - std::abs(off)) * n + 0.5f);
        // the front fades in over the same ring behind: no dark under its gold there, it would show as a notch
        to.Over(i, {0.05f, 0.02f, 0.06f}, Clamp((d.ring * 0.62f - std::abs(off)) * n + 0.5f) * (front ? 1 - gold : 1) * part);
        float k = std::clamp(off / (d.ring * 0.46f), -1.0f, 1.0f);
        Vec normal{dx / q * k, dy / q * k, std::sqrt(1 - k * k)};
        float light = Clamp(Dot(normal, key)), back = Clamp(-normal.x * key.x - normal.y * key.y);
        Vec c = Vec{0.30f, 0.10f, 0.05f} * (1 - light) + Vec{1, 0.66f, 0.13f} * (light * 1.15f);
        c = c + Vec{0.7f, 0.6f, 0.35f} * std::pow(Clamp(Dot(normal, half)), 18.0f) + Vec{0.35f, 0.1f, 0.7f} * (back * back);
        to.Over(i, c, gold * part);
    });
}

Canvas Compose(const Art& art, const Design& d) {
    Canvas to(d.canvas);
    float n = float(d.canvas);
    if (d.blade) DrawBlade(art, to);
    std::vector<float> lines(to.a.size());
    Each(to.n, [&](size_t i, float x, float y) {
        float dx = x - d.x, dy = y - d.y, q = std::hypot(dx, dy), shade = std::pow(Clamp(1 - q / d.radius), 0.7f);
        if (q > d.radius - 0.02f) to.Light(i, {0.25f, 0.35f, 1}, std::pow(Clamp(1 - (q - d.radius) / 0.07f), 2.0f) * 0.8f);
        to.Over(i, d.outer * (1 - shade) + d.inner * shade, Clamp((d.radius - q) * n + 0.5f));
        if (d.sign <= 0 || q >= d.radius) return;
        float bright = SampleSmooth(art.emblem, dx / (2.18f * d.radius) + 0.5f, dy / (2.18f * d.radius) + 0.5f), line = Clamp((bright - 0.52f) / 0.16f);
        float inside = Clamp((d.radius - q) * 40) * d.sign;
        lines[i] = line * line * (3 - 2 * line) * inside;
        to.Light(i, {0.05f, 0.45f, 0.95f}, Clamp((bright - 0.22f) / 0.3f) * 0.55f * inside);
    });
    if (d.sign > 0) {
        std::vector<float> soft = Blur(lines, to.n, 0.02f);
        Each(to.n, [&](size_t i, float x, float y) {
            to.Light(i, {0.1f, 0.6f, 1}, soft[i] * 0.9f * Clamp((d.radius - std::hypot(x - d.x, y - d.y)) * 40));
            to.Light(i, {0.55f, 0.95f, 1}, lines[i] * 0.9f);
        });
    }
    DrawRing(to, d, false);

    // he stands with his arms spread in the file: they go down, and the blades on his back out of sight
    Scene s(d.canvas);
    Pose pose(kBodyBones);
    pose[18] = AboutZ(-72);
    pose[19] = AboutZ(72);
    pose[14] = pose[15] = AboutX(-60);
    Camera cam{AboutX(d.pitch) * AboutY(d.yaw), {0, d.look_at, 0}, d.scale * n, 220, d.x * n, d.look_y * n};
    DrawModel(art.body, pose, {}, cam, kSuit, s);
    DrawModel(art.head, {}, {}, cam, kFace, s);
    // the suit is just changing: the gun form's helmet grows over one half of his face, and over his hair
    for (size_t i = 0; i < s.depth.size(); i++)
        if (s.kind[i] == kFace) s.depth[i] = 1e9f;
    DrawModel(art.helmet, {}, {0.78f, {-0.4f, 60.6f, 0.6f}, d.edge, d.edge_glow}, cam, kMask, s);
    std::vector<float> cover = s.cover, shadow(cover.size()), shine(cover.size());
    Each(to.n, [&](size_t i, float x, float y) {  // cut off by the disc below, free above
        if (y >= d.y - kFree) cover[i] *= Clamp((d.radius - 0.2f * d.ring - std::hypot(x - d.x, y - d.y)) * n + 0.5f);
    });
    int right = int(0.018f * n), down = int(0.012f * n);
    for (int y = down; y < to.n; y++)
        for (int x = right; x < to.n; x++) shadow[size_t(y) * to.n + x] = cover[size_t(y - down) * to.n + x - right];
    shadow = Blur(std::move(shadow), to.n, 0.016f);
    Each(to.n, [&](size_t i, float x, float y) {
        to.Over(i, {0.03f, 0, 0.08f}, shadow[i] * 0.75f * Clamp((d.radius + d.ring / 2 - std::hypot(x - d.x, y - d.y)) * n + 0.5f));
    });
    Outline(to, cover, d.outline);
    Lamp metal;
    metal.key_colour = {1.05f, 1.08f, 1.05f};
    metal.around = {0.26f, 0.32f, 0.44f};
    metal.warm = 0.3f;
    metal.violet = 0.8f;
    metal.shine = 1.1f;
    metal.gain = 1.35f * d.mask;
    Each(to.n, [&](size_t i, float, float y) {
        if (cover[i] <= 0) return;
        bool mask = s.kind[i] == kMask;
        float stone = mask ? Clamp(s.colour[i].z - s.colour[i].y * 1.6f) * d.stone : 0;  // the only blue on it
        Vec c = Contrast(mask ? Lit(s, i, metal) * Vec{0.90f, 1.10f, 1.18f} : Lit(s, i, d.lamp)) + Vec{0.35f, 0.3f, 0.8f} * stone;
        shine[i] = Clamp(std::max({s.glow[i].x, s.glow[i].y, s.glow[i].z}) + stone) * cover[i];
        to.Over(i, c * (1 - 0.35f * Clamp((y - d.y - 0.14f) / 0.3f)) + s.glow[i] * (mask ? 1 : d.emblem), cover[i]);
    });
    shine = Blur(std::move(shine), to.n, 0.02f);
    for (size_t i = 0; i < shine.size(); i++) to.Light(i, {0.35f, 0.5f, 1}, shine[i] * 0.8f);
    DrawRing(to, d, true);
    return to;
}

// the mean of what each pixel covers; sharp: how far each is then moved away from the pixels beside it
Picture Shrink(const Canvas& from, int n, float sharp) {
    std::vector<std::array<float, 4>> px(size_t(n) * n);
    float scale = float(from.n) / n;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            float left = x * scale, right = left + scale, top = y * scale, bottom = top + scale;
            auto& sum = px[size_t(y) * n + x];
            for (int v = int(top); v < std::min(from.n, int(std::ceil(bottom))); v++)
                for (int u = int(left); u < std::min(from.n, int(std::ceil(right))); u++) {
                    float w = std::max(0.0f, std::min(right, u + 1.0f) - std::max(left, float(u))) *
                              std::max(0.0f, std::min(bottom, v + 1.0f) - std::max(top, float(v))) / (scale * scale);
                    size_t i = size_t(v) * from.n + u;
                    sum[0] += from.c[i].x * w;
                    sum[1] += from.c[i].y * w;
                    sum[2] += from.c[i].z * w;
                    sum[3] += from.a[i] * w;
                }
        }
    Picture out{n, n, std::vector<uint32_t>(px.size())};
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            auto at = [&](int u, int v) -> const std::array<float, 4>& { return px[size_t(std::clamp(v, 0, n - 1)) * n + std::clamp(u, 0, n - 1)]; };
            const auto& c = at(x, y);
            float a = Clamp(c[3]);
            uint32_t rgba = uint32_t(a * 255 + 0.5f) << 24;
            for (int k = 0; k < 3 && a > 0; k++) {
                float mean = (at(x - 1, y)[k] + at(x + 1, y)[k] + at(x, y - 1)[k] + at(x, y + 1)[k]) / 4;
                float v = std::clamp(c[k] + (c[k] - mean) * sharp, 0.0f, a);
                rgba |= uint32_t(v / a * 255 + 0.5f) << (8 * k);
            }
            out.px[size_t(y) * n + x] = rgba;
        }
    return out;
}

// ---- the file

void Put16(std::string& s, uint32_t v) {
    s += char(v);
    s += char(v >> 8);
}
void Put32(std::string& s, uint32_t v) {
    Put16(s, v);
    Put16(s, v >> 16);
}
uint32_t Bgra(uint32_t c) { return (c & 0xFF00FF00) | (c & 255) << 16 | (c >> 16 & 255); }

// a 32 bit bitmap: every Windows program reads those
std::string Bitmap(const Picture& p) {
    std::string out;
    for (uint32_t v : {40u, uint32_t(p.width), uint32_t(p.height * 2), 1u | 32u << 16, 0u, 0u, 0u, 0u, 0u, 0u}) Put32(out, v);
    for (int y = p.height - 1; y >= 0; y--)
        for (int x = 0; x < p.width; x++) Put32(out, Bgra(p.px[size_t(y) * p.width + x]));
    out.append(size_t((p.width + 31) / 32 * 4) * p.height, '\0');  // the old mask, unused with alpha
    return out;
}

// empty when Windows cannot. Needs COM on its thread
std::string Png(const Picture& p) {
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IStream> stream;
    ComPtr<IWICBitmapEncoder> file;
    ComPtr<IWICBitmapFrameEncode> frame;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return {};
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) || FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &file))) return {};
    if (FAILED(file->Initialize(stream.Get(), WICBitmapEncoderNoCache)) || FAILED(file->CreateNewFrame(&frame, nullptr))) return {};
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame->Initialize(nullptr)) || FAILED(frame->SetSize(UINT(p.width), UINT(p.height))) || FAILED(frame->SetPixelFormat(&format)) ||
        format != GUID_WICPixelFormat32bppBGRA)
        return {};
    std::vector<uint32_t> rows;
    for (uint32_t c : p.px) rows.push_back(Bgra(c));
    if (FAILED(frame->WritePixels(UINT(p.height), UINT(p.width * 4), UINT(rows.size() * 4), reinterpret_cast<BYTE*>(rows.data()))) ||
        FAILED(frame->Commit()) || FAILED(file->Commit()))
        return {};
    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || FAILED(stream->Seek({}, STREAM_SEEK_SET, nullptr))) return {};
    std::string out(size_t(stat.cbSize.QuadPart), '\0');
    ULONG got = 0;
    return SUCCEEDED(stream->Read(out.data(), ULONG(out.size()), &got)) && got == out.size() ? out : std::string();
}

}  // namespace

// HSMX, u32 size, u32 3, the name, the materials' names, the bones each group of parts uses, the parts, then the vertices
// and the triangles. The bones' places come before it (TNOJ), the materials' pictures after it (docs/desktop_icon.md)
bool ReadModel(const std::string& d, const std::string& name, Model& out) {
    const std::string start = std::string("\3\0\0\0", 4) + name + '\0';
    size_t at = 0;
    do {
        at = d.find(start, at + 1);
        if (at == std::string::npos) return false;
    } while (at < 8 || d.compare(at - 8, 4, "HSMX") != 0);
    const size_t begin = at - 8;
    at += start.size();

    Model m;
    auto number = [&](uint32_t& v, uint32_t most) {
        if (!Get(d, at, v) || v > most) return false;
        at += 4;
        return true;
    };
    uint32_t materials, bones, groups, parts;
    if (!number(materials, 64) || !materials) return false;
    for (uint32_t i = 0; i < materials; i++) {
        size_t end = d.find('\0', at);
        if (end == std::string::npos || end - at > 128) return false;
        m.materials.push_back(d.substr(at, end - at));
        at = end + 1;
    }
    if (!number(bones, 128) || !number(groups, 256)) return false;
    std::vector<std::vector<uint32_t>> used(groups);
    for (auto& g : used) {
        uint32_t kind, count, bone;
        if (!number(kind, 16) || !number(count, 32)) return false;
        for (uint32_t i = 0; i < count; i++) {
            if (!number(bone, 127) || bone >= bones) return false;
            g.push_back(bone);
        }
    }
    if (!number(parts, 1024)) return false;
    uint32_t triangles = 0;
    for (uint32_t i = 0; i < parts; i++) {
        at++;  // solid or not
        uint32_t kind, group, least, count;
        Model::Part p;
        if (!number(kind, 16) || !number(group, 255) || group >= groups || !number(p.material, 63) || p.material >= materials) return false;
        if (!number(p.triangles, 65536) || !number(p.first, 65536 * 3) || !number(least, 65535) || !number(count, 65536)) return false;
        p.bones = used[group];
        if (bones && p.bones.empty()) return false;
        triangles += p.triangles;
        m.parts.push_back(std::move(p));
    }
    // vertices for models in one piece, then two numbers, then those that bones move
    uint32_t size[2], count[2], other;
    if (!number(size[0], 8 << 20) || !number(count[0], 65536) || !number(other, 8 << 20) || !number(other, 65536)) return false;
    if (!number(size[1], 8 << 20) || !number(count[1], 65536)) return false;
    const int kind = bones ? 1 : 0;
    const uint32_t step = bones ? 80 : 36;
    if (!count[kind] || count[1 - kind] || size[1 - kind] || size[kind] != count[kind] * step || d.size() - at < size[kind]) return false;
    for (uint32_t i = 0; i < count[kind]; i++, at += step) {
        Model::Vertex v;
        float uv[2];
        if (bones) {
            Get(d, at, v.at);
            Get(d, at + 36, v.normal);
            Get(d, at + 60, v.weight);
            Get(d, at + 72, uv);
            for (int k = 0; k < 3; k++) {
                v.slot[k] = uint8_t(d[at + 52 + size_t(k) * 2]) / 4;  // as the console's vertex program counts
                if (!Sane(v.at[k]) || !(v.weight[k] >= 0 && v.weight[k] <= 1.01f)) return false;
            }
        } else {
            Get(d, at, v.at[0]);
            Get(d, at + 12, v.normal);
            Get(d, at + 28, uv);
        }
        if (!Sane(v.at[0]) || !Sane(v.normal) || !Sane(uv[0]) || !Sane(uv[1])) return false;
        v.u = uv[0];
        v.v = uv[1];
        m.vertices.push_back(v);
    }
    uint32_t bytes;
    if (!number(bytes, 8 << 20) || bytes != triangles * 6 || d.size() - at < bytes) return false;
    m.indices.resize(bytes / 2);
    std::memcpy(m.indices.data(), d.data() + at, bytes);
    at += bytes;
    for (uint16_t i : m.indices)
        if (i >= m.vertices.size()) return false;
    for (const Model::Part& p : m.parts)
        if (p.first > m.indices.size() || m.indices.size() - p.first < size_t(p.triangles) * 3) return false;

    if (bones) {
        size_t joints = d.rfind("TNOJ", begin);
        if (joints == std::string::npos || !ReadBones(d, joints + 8, m.bones) || m.bones.size() != bones) return false;
    }
    size_t end = d.find("DNST", at);
    if (end == std::string::npos) return false;
    hd::Textures found;
    hd::Find(d.substr(at, end + 8 - at), found);
    m.pictures.resize(materials);
    for (auto& [key, t] : found)
        for (uint32_t i = 0; i < materials; i++)
            if (t.level && t.name == m.materials[i]) m.pictures[i] = hd::Decode(t);
    for (const Model::Part& p : m.parts)
        if (m.pictures[p.material].px.empty()) return false;
    out = std::move(m);
    return true;
}

bool ReadArt(const source::Check& good, Art& out, std::string& error) {
    if (good.verdict != source::Verdict::Good) {
        error = good.message;
        return false;
    }
    std::string file;
    Art art;
    auto model = [&](const char* name, Model& m) {
        if (ReadModel(file, name, m)) return true;
        error = std::string(name) + " could not be read from your copy of the game.";
        return false;
    };
    if (!ReadSome(good, kCommon, file, error) || !model(kBody, art.body)) return false;
    if (!ReadSome(good, kLevel, file, error) || !model(kHead, art.head) || !model(kHelmet, art.helmet) || !model(kBlade, art.blade)) return false;
    for (size_t i = 0; i < art.body.materials.size(); i++)
        if (art.body.materials[i] == kEmblem) art.emblem = art.body.pictures[i];
    if (art.body.bones.size() != kBodyBones || art.emblem.px.empty()) {
        error = "The hero's model is not the one expected.";
        return false;
    }
    out = std::move(art);
    return true;
}

std::vector<Picture> Draw(const Art& art) {
    Design full;
    full.canvas = 1024;
    full.y = 0.565f;
    full.radius = 0.395f;
    full.ring = 0.055f;
    full.yaw = -18;
    full.pitch = -5;  // seen from a little below
    full.scale = 0.049f;
    full.look_at = 57.3f;
    full.look_y = 0.45f;
    full.outline = 0.008f;
    full.emblem = 0.5f;
    full.sign = 1;
    full.edge = 1;
    full.edge_glow = 0.2f;
    full.stone = 3.2f;
    full.mask = 1;
    full.blade = true;
    full.inner = {0.08f, 0.42f, 0.95f};
    full.outer = {0.05f, 0.03f, 0.26f};
    // no blade and no emblem: two halves of a face, light and blue, in a broad golden ring are what is left at 16 pixels
    Design tiny = full;
    tiny.canvas = 480;
    tiny.y = 0.525f;
    tiny.radius = 0.41f;
    tiny.ring = 0.10f;
    tiny.yaw = -8;
    tiny.pitch = 3;
    tiny.scale = 0.078f;
    tiny.look_at = 60.3f;
    tiny.look_y = 0.50f;
    tiny.outline = 0.022f;
    tiny.sign = 0;
    tiny.edge = 1.1f;
    tiny.edge_glow = 0.3f;
    tiny.stone = 3.5f;
    tiny.mask = 1.25f;
    tiny.blade = false;
    tiny.inner = {0.12f, 0.55f, 1};
    tiny.outer = {0.08f, 0.10f, 0.55f};
    tiny.lamp.warm = 0.64f;
    tiny.lamp.violet = 1.36f;
    tiny.lamp.gain = 1.1f;
    Canvas large = Compose(art, full), little = Compose(art, tiny);
    std::vector<Picture> out;
    for (int n : kSizes) out.push_back(Shrink(n <= kSmallUpTo ? little : large, n, n <= 24 ? 0.6f : n <= 48 ? 0.4f : n <= 64 ? 0.25f : 0));
    return out;
}

std::vector<Picture> Plain(const look::Look& look) {
    std::vector<Picture> out;
    for (int n : kSizes) out.push_back(look::Resize(n <= 48 ? look.icon : look.title, n, n));  // the title's words cannot be read this small
    return out;
}

std::string File(const std::vector<Picture>& pictures, bool plain) {
    std::string head, body;
    Put16(head, 0);
    Put16(head, 1);
    Put16(head, uint32_t(pictures.size()));
    size_t at = 6 + 16 * pictures.size();
    for (const Picture& p : pictures) {
        std::string one = p.width >= 256 ? Png(p) : std::string();  // as Windows itself does; a bitmap would take 270 KB
        if (one.empty()) one = Bitmap(p);
        head += char(p.width & 255);  // 0 means 256
        head += char(p.height & 255);
        Put16(head, 0);
        Put16(head, 1);
        Put16(head, 32);
        Put32(head, uint32_t(one.size()));
        Put32(head, uint32_t(at + body.size()));
        body += one;
    }
    std::string out = head + body;
    return out + kMark + (plain ? kSimple : kDrawn) + Sha1(out.data(), out.size());
}

void* Handle(const std::string& ico, int size) {
    uint16_t count;
    if (!Get(ico, 4, count)) return nullptr;
    size_t best = 0;
    int best_size = 0;
    for (size_t i = 0; i < count; i++) {
        size_t row = 6 + i * 16;
        if (row + 16 > ico.size()) return nullptr;
        int n = uint8_t(ico[row]) ? uint8_t(ico[row]) : 256;
        if (!best_size || (best_size < size ? n > best_size : n >= size && n < best_size)) best = row, best_size = n;
    }
    uint32_t bytes, at;
    if (!best_size || !Get(ico, best + 8, bytes) || !Get(ico, best + 12, at) || at > ico.size() || ico.size() - at < bytes) return nullptr;
    std::string one = ico.substr(at, bytes);
    return CreateIconFromResourceEx(reinterpret_cast<BYTE*>(one.data()), bytes, TRUE, 0x00030000, size, size, 0);
}

bool Current(const fs::path& exe_dir) {
    std::string ico;
    std::error_code ec;
    fs::path file = exe_dir / look::kIconFile;
    if (fs::file_size(file, ec) > 4u << 20 || ec || !ReadFile(file, ico)) return false;
    const std::string mark = std::string(kMark) + kDrawn;
    if (ico.size() < mark.size() + 40) return false;
    size_t end = ico.size() - 40 - mark.size();
    return ico.compare(end, mark.size(), mark) == 0 && Sha1(ico.data(), end) == ico.substr(end + mark.size());
}

bool Make(const source::Check& good, const fs::path& exe_dir, std::string& error) {
    HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::string ico;
    try {
        Art art;
        look::Look look;
        std::string why;
        if (ReadArt(good, art, why)) ico = File(Draw(art), false);
        else if (look::Read(good, look, error)) ico = File(Plain(look), true);
        if (!ico.empty()) error = why;
    } catch (const std::exception& e) {  // no memory
        ico.clear();
        error = e.what();
    }
    if (SUCCEEDED(com)) CoUninitialize();
    fs::path file = exe_dir / look::kIconFile;
    std::string old;
    if (ico.empty()) return false;
    if (ReadFile(file, old) && old == ico) return true;
    if (!WriteFileAtomic(file, ico, error)) return false;
    SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW, file.c_str(), nullptr);  // a shortcut made earlier shows it at once
    return true;
}

bool Maker::Poll(const source::Check& game, const fs::path& exe_dir) {
    if (job_.valid()) {
        if (job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        failed_ = !job_.get();
        settled_ = true;
        return !failed_;
    }
    if (GetTickCount64() < next_) return false;
    next_ = GetTickCount64() + 1000;
    if (game.verdict != source::Verdict::Good || launch::CodeState(exe_dir, game.xbe_sha1) != launch::Code::Ready) {
        settled_ = false;
        return false;
    }
    std::error_code ec;
    bool fresh = game_ != game.path;
    if (!fresh && (failed_ || fs::exists(exe_dir / look::kIconFile, ec))) {
        settled_ = true;
        return false;
    }
    game_ = game.path;
    failed_ = false;
    if (fresh && Current(exe_dir)) return settled_ = true;
    settled_ = false;
    try {
        job_ = std::async(std::launch::async, [game, exe_dir] {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);  // the game may be starting
            std::string error;
            return Make(game, exe_dir, error);
        });
    } catch (const std::system_error&) {
        failed_ = settled_ = true;
    }
    return false;
}

}  // namespace ae::icon
