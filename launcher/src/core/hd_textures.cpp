#include "core/hd_textures.h"

#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <functional>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>

#include "core/download.h"
#include "core/launch.h"
#include "core/settings.h"
#include "kernel/disc.h"

namespace ae::hd {

namespace {

// console texture formats
constexpr uint32_t kA1R5G5B5 = 0x02, kA8R8G8B8 = 0x06, kP8 = 0x0B;

constexpr char kMedia[] = "ODB Data\\ODB MEDIA\\";
constexpr int kBorder = 16;       // original pixels around what the upscaler gets
constexpr int kMaxSide = 1024;    // of an original
constexpr size_t kBatch = 64;     // textures given to the upscaler at a time
constexpr char kManifest[] = "manifest.txt";
// the first line, by Detail. The one for 1440p is also what launchers before 28 December 2026 made, all four times larger
constexpr const char* kManifestHeads[] = {"Alter Echo HD textures 1", "Alter Echo HD textures 2160"};
constexpr uint64_t kBytes[] = {320ull << 20, 1220ull << 20};     // what a set takes, by Detail
constexpr uint64_t kRoom[] = {900ull << 20, 2300ull << 20};      // free space asked for: the textures, the tool and one batch
constexpr int kMiddle = 2;         // what is left of the first pass's kScale for the second
constexpr int kMaxMade = 4096;     // the longer side of a replacement
constexpr int kHeavy = 1 << 22;    // pixels of a replacement worked on one at a time: the numbers of a larger one take 1 GB

template <typename T>
bool Get(const std::string& d, size_t at, T& v) {
    if (at > d.size() || d.size() - at < sizeof(T)) return false;
    std::memcpy(&v, d.data() + at, sizeof(T));
    return true;
}

bool PowerOfTwo(int v) { return v > 0 && !(v & (v - 1)); }

// where a pixel is in the console's order: the bits of x and y take turns until an axis runs out
std::vector<uint32_t> Order(int w, int h) {
    std::vector<uint32_t> out(size_t(w) * h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint32_t at = 0, bit = 0;
            for (int i = 0; (1 << i) < w || (1 << i) < h; i++) {
                if ((1 << i) < w) at |= uint32_t(x >> i & 1) << bit++;
                if ((1 << i) < h) at |= uint32_t(y >> i & 1) << bit++;
            }
            out[size_t(y) * w + x] = at;
        }
    return out;
}

// a picture's rows into the console's order, size bytes a pixel
std::string Swizzle(const char* rows, int w, int h, int size) {
    std::string out(size_t(w) * h * size, '\0');
    std::vector<uint32_t> order = Order(w, h);
    for (size_t i = 0; i < order.size(); i++) std::memcpy(&out[size_t(order[i]) * size], rows + i * size, size_t(size));
    return out;
}

// gpu::Hash (sdk/runtime/gpu/shaders.cpp), which names the textures: the two must stay the same
uint64_t Hash(const void* p, size_t n, uint64_t h = 1469598103934665603ull) {
    constexpr uint64_t k0 = 0x9E3779B97F4A7C15ull, k1 = 0xE7037ED1A0B428DBull;
    auto mix = [](uint64_t a, uint64_t b) {
        unsigned __int128 r = static_cast<unsigned __int128>(a) * b;
        return uint64_t(r) ^ uint64_t(r >> 64);
    };
    const uint8_t* b = static_cast<const uint8_t*>(p);
    uint64_t seed = h ^ k0;
    size_t i = 0;
    for (; i + 16 <= n; i += 16) {
        uint64_t x, y;
        std::memcpy(&x, b + i, 8);
        std::memcpy(&y, b + i + 8, 8);
        seed = mix(x ^ k1, y ^ seed);
    }
    if (size_t r = n - i) {
        uint64_t x = 0, y = 0;
        if (r >= 8) {
            std::memcpy(&x, b + i, 8);
            std::memcpy(&y, b + n - 8, 8);
        } else {
            std::memcpy(&x, b + i, r);
        }
        seed = mix(x ^ k1, y ^ seed ^ r);
    }
    return mix(seed ^ k0, uint64_t(n) ^ k1);
}

uint32_t SwapRedBlue(uint32_t c) { return (c & 0xFF00FF00) | (c & 255) << 16 | (c >> 16 & 255); }

void Add(Texture t, Textures& out) {
    uint64_t key = Key(t);
    auto [it, fresh] = out.emplace(key, std::move(t));
    if (!fresh) it->second.level |= t.level;
}

// a mesh's texture list: how many materials and images, the materials, the images, the pixels' size, the pixels
void AddLevelTextures(const std::string& d, size_t names, uint32_t names_size, size_t at, size_t end, Textures& out) {
    uint16_t materials, images;
    size_t begin = at;
    if (!Get(d, at, materials) || !Get(d, at + 2, images)) return;
    struct Material {
        uint32_t name;
        int32_t image, palette;
    };
    std::vector<Material> list;
    at += 4;
    for (int i = 0; i < materials; i++) {
        Material m{};
        uint8_t smaller;
        if (!Get(d, at, m.name) || !Get(d, at + 7, m.image) || !Get(d, at + 11, smaller)) return;
        at += 12 + size_t(smaller) * 4;
        if (!Get(d, at, m.palette) || at > end) return;
        at += 4;
        list.push_back(m);
    }
    struct Image {
        uint32_t w, h, bits, offset;
    };
    size_t table = at, pixels = table + size_t(images) * sizeof(Image) + 4;
    if (begin > end || pixels > end) return;
    // An image as the console has it, empty when it is not all there. Most start with SWIZ and are in the console's
    // order; the others are rows, with red and blue the other way round. A palette is a list and stays one
    auto read = [&](int32_t index, Image& im, bool palette) -> std::string {
        if (index < 0 || index >= images || !Get(d, table + size_t(index) * sizeof(Image), im)) return {};
        if ((im.bits != 8 && im.bits != 16 && im.bits != 32) || im.w > kMaxSide || im.h > kMaxSide) return {};
        if (!PowerOfTwo(int(im.w)) || !PowerOfTwo(int(im.h))) return {};
        size_t from = pixels + size_t(im.offset), size = size_t(im.w) * im.h * im.bits / 8;
        bool ready = from < end && d.compare(from, 4, "SWIZ") == 0;
        if (ready) from += 4;
        if (from > end || end - from < size) return {};
        std::string data = d.substr(from, size);
        if (ready) return data;
        for (size_t i = 0; im.bits == 32 && i < size; i += 4) std::swap(data[i], data[i + 2]);
        return palette ? data : Swizzle(data.data(), int(im.w), int(im.h), int(im.bits / 8));
    };
    for (const Material& m : list) {
        Texture t;
        Image im{};
        t.level = true;
        t.data = read(m.image, im, false);
        if (t.data.empty()) continue;
        t.format = im.bits == 32 ? kA8R8G8B8 : im.bits == 16 ? kA1R5G5B5 : kP8;
        if (im.bits == 8) {
            Image colours{};
            std::string raw = read(m.palette, colours, true);
            if (colours.bits != 32 || raw.size() != 1024) continue;
            t.palette.resize(256);
            std::memcpy(t.palette.data(), raw.data(), raw.size());
        }
        t.width = int(im.w);
        t.height = int(im.h);
        if (m.name < names_size) t.name = d.c_str() + names + m.name;  // the names end in a 0
        Add(std::move(t), out);
    }
}

// a mesh: OTS, u16 version, u32 size of the names, the names, u32, then chunks up to DNST
void AddMesh(const std::string& d, size_t at, Textures& out) {
    uint32_t size;
    if (!Get(d, at + 5, size) || size > 1 << 20) return;
    size_t names = at + 9, p = names + size + 4;
    if (p > d.size() || (size && d[names + size - 1])) return;
    while (p + 8 <= d.size() && d.compare(p, 4, "DNST") != 0) {
        for (int i = 0; i < 4; i++)
            if (d[p + i] < 0x20 || d[p + i] > 0x7E) return;
        uint32_t bytes;
        Get(d, p + 4, bytes);
        if (d.size() - p - 8 < bytes) return;
        if (d.compare(p, 4, "TXBX") == 0) AddLevelTextures(d, names, size, p + 8, p + 8 + bytes, out);
        p += 8 + size_t(bytes);
    }
}

// most TGA files stand behind their name: name, 0, u32 size, file. at: where the name ends
void AddNamedTga(const std::string& d, size_t at, Textures& out) {
    uint32_t size;
    if (!Get(d, at + 1, size) || size < 18 || d.size() - at - 5 < size) return;
    size_t name = at;
    while (name && at - name < 64 && d[name - 1] >= 0x20 && d[name - 1] < 0x7F) name--;
    AddTga(d.substr(name, at - name), d.substr(at + 5, size), out);
}

// XETR: u32, the name in 64 bytes, u32 size, TGA file
void AddOneTga(const std::string& d, size_t at, Textures& out) {
    uint32_t size;
    if (!Get(d, at + 72, size) || d.size() - at - 76 < size) return;
    std::string name = d.substr(at + 8, 64);
    AddTga(name.c_str(), d.substr(at + 76, size), out);
}

// ---- pictures as numbers

// one channel or three, 0 to 255
struct Planes {
    int w = 0, h = 0;
    std::vector<float> v;  // R G B, R G B ...
    float* At(int x, int y) { return &v[(size_t(y) * w + x) * 3]; }
    const float* At(int x, int y) const { return &v[(size_t(y) * w + x) * 3]; }
};
Planes Blank(int w, int h) { return {w, h, std::vector<float>(size_t(w) * h * 3)}; }

Planes ToPlanes(const Picture& p) {
    Planes out = Blank(p.width, p.height);
    for (size_t i = 0; i < p.px.size(); i++)
        for (int c = 0; c < 3; c++) out.v[i * 3 + c] = float(p.px[i] >> (8 * c) & 255);
    return out;
}

Planes Shrink(const Planes& p, int by) {
    Planes out = Blank(p.w / by, p.h / by);
    for (int y = 0; y < p.h; y++)
        for (int x = 0; x < p.w; x++)
            for (int c = 0; c < 3; c++) out.At(x / by, y / by)[c] += p.At(x, y)[c] / float(by * by);
    return out;
}

// scale times larger, through the points (Catmull-Rom), the edge repeated outside
Planes Enlarge(const Planes& p, int scale) {
    std::vector<std::array<float, 4>> weight(static_cast<size_t>(scale));
    for (int i = 0; i < scale; i++) {
        float t = (i + 0.5f) / float(scale) - 0.5f;
        if (t < 0) t += 1;
        weight[size_t(i)] = {((-0.5f * t + 1) * t - 0.5f) * t, (1.5f * t - 2.5f) * t * t + 1, ((-1.5f * t + 2) * t + 0.5f) * t, (0.5f * t - 0.5f) * t * t};
    }
    auto first = [scale](int at) { return at / scale - (at % scale < scale / 2 ? 2 : 1); };
    Planes wide = Blank(p.w * scale, p.h), out = Blank(p.w * scale, p.h * scale);
    for (int y = 0; y < wide.h; y++)
        for (int x = 0; x < wide.w; x++)
            for (int k = 0; k < 4; k++)
                for (int c = 0; c < 3; c++)
                    wide.At(x, y)[c] += weight[size_t(x % scale)][size_t(k)] * p.At(std::clamp(first(x) + k, 0, p.w - 1), y)[c];
    for (int y = 0; y < out.h; y++)
        for (int k = 0; k < 4; k++) {
            const float* from = wide.At(0, std::clamp(first(y) + k, 0, p.h - 1));
            float* to = out.At(0, y);
            for (int i = 0; i < out.w * 3; i++) to[i] += weight[size_t(y % scale)][size_t(k)] * from[i];
        }
    return out;
}

// the darkest and brightest of the original around each pixel
struct Range {
    Planes low, high;
    explicit Range(const Planes& p) : low(p), high(p) {
        for (int y = 0; y < p.h; y++)
            for (int x = 0; x < p.w; x++)
                for (int k = std::max(y - 1, 0); k <= std::min(y + 1, p.h - 1); k++)
                    for (int i = std::max(x - 1, 0); i <= std::min(x + 1, p.w - 1); i++)
                        for (int c = 0; c < 3; c++) {
                            low.At(x, y)[c] = std::min(low.At(x, y)[c], p.At(i, k)[c]);
                            high.At(x, y)[c] = std::max(high.At(x, y)[c], p.At(i, k)[c]);
                        }
    }
    void Keep(Planes& big) const {
        const int by = big.w / low.w;
        for (int y = 0; y < big.h; y++)
            for (int x = 0; x < big.w; x++)
                for (int c = 0; c < 3; c++) {
                    float& v = big.At(x, y)[c];
                    v = std::clamp(v, low.At(x / by, y / by)[c], high.At(x / by, y / by)[c]);
                }
    }
};

// Rock and walls lose their grain in the upscaler. What the enlarged picture lacks, once shrunk again, is added back
// limit: no pixel brighter or darker than the original ones around it, or rings show around hard edges. It belongs into
// the rounds, so that the next one makes up for what it took away
void RestoreGrain(const Planes& original, Planes& big, const Range* limit) {
    const int scale = big.w / original.w;
    for (int round = 0; round < (limit ? 6 : 3); round++) {
        Planes lost = Shrink(big, scale);
        for (size_t i = 0; i < lost.v.size(); i++) lost.v[i] = original.v[i] - lost.v[i];
        Planes add = Enlarge(lost, scale);
        for (int y = 0; y < big.h; y++)
            for (int x = 0; x < big.w; x++)
                for (int c = 0; c < 3; c++) {
                    float& v = big.At(x, y)[c];
                    v += add.At(x, y)[c];
                    v = std::clamp(v, 0.0f, 255.0f);
                }
        if (limit) limit->Keep(big);
    }
}

// The upscaler draws lines and grids where the original only hints at them, most of all in pale level textures. What it
// adds to a plain enlargement stays below this share of the original's own contrast, so the art keeps its look
bool LimitNewDetail(const Planes& original, Planes& big, double most) {
    double sum = 0, squares = 0, added = 0;
    for (float v : original.v) sum += v, squares += double(v) * v;
    double n = double(original.v.size()), contrast = std::sqrt(std::max(squares / n - sum / n * (sum / n), 0.0));
    Planes plain = Enlarge(original, big.w / original.w);
    for (size_t i = 0; i < big.v.size(); i++) added += double(big.v[i] - plain.v[i]) * (big.v[i] - plain.v[i]);
    added = std::sqrt(added / double(big.v.size()));
    if (added <= most * contrast) return false;
    float keep = float(most * contrast / added);
    for (size_t i = 0; i < big.v.size(); i++) big.v[i] = std::clamp(plain.v[i] + (big.v[i] - plain.v[i]) * keep, 0.0f, 255.0f);
    return true;
}

// Leaves of a second pass only what is finer than the first one's result. Nearly grey textures take no more: a whole second
// pass draws hairline cracks and doubles their edges
void KeepFiner(const Planes& first, Planes& big) {
    const int scale = big.w / first.w;
    const Planes plain = Enlarge(first, scale), coarse = Enlarge(Shrink(big, scale), scale);
    for (size_t i = 0; i < big.v.size(); i++) big.v[i] += plain.v[i] - coarse.v[i];
}

float Difference(const Planes& a, const Planes& b) {
    double sum = 0;
    for (size_t i = 0; i < a.v.size(); i++) sum += std::abs(a.v[i] - b.v[i]);
    return float(sum / double(a.v.size()));
}

// the textures whose colour comes from the model's own shading
bool NearlyGrey(const Picture& p) {
    uint64_t sum = 0;
    for (uint32_t c : p.px) {
        int r = c & 255, g = c >> 8 & 255, b = c >> 16 & 255;
        sum += uint64_t(std::max({r, g, b}) - std::min({r, g, b}));
    }
    return sum < p.px.size() * 12;
}

// whether a picture goes on at its opposite edge: the step across it is like the steps beside it
bool Repeats(const Picture& p, bool across) {
    int along = across ? p.height : p.width, last = (across ? p.width : p.height) - 1;
    auto at = [&](int i, int k) { return across ? p.px[size_t(k) * p.width + i] : p.px[size_t(i) * p.width + k]; };
    auto step = [&](int i, int j) {
        double sum = 0;
        for (int k = 0; k < along; k++)
            for (int c = 0; c < 32; c += 8) sum += std::abs(int(at(i, k) >> c & 255) - int(at(j, k) >> c & 255));
        return sum / along;
    };
    return step(0, last) <= 2 * std::max(step(0, 1), step(last - 1, last)) + 16;
}

Picture Border(const Picture& p, bool repeat_x, bool repeat_y) {
    auto from = [](int i, int n, bool repeat) { return repeat ? ((i - kBorder) % n + n) % n : std::clamp(i - kBorder, 0, n - 1); };
    Picture out{p.width + 2 * kBorder, p.height + 2 * kBorder, {}};
    out.px.reserve(size_t(out.width) * out.height);
    for (int y = 0; y < out.height; y++)
        for (int x = 0; x < out.width; x++)
            out.px.push_back(p.px[size_t(from(y, p.height, repeat_y)) * p.width + from(x, p.width, repeat_x)]);
    return out;
}

// ---- BC7

// Mode 6 alone: two colours with alpha, 7 bits and a shared low bit each, and 16 steps between them. The other modes
// help blocks with several distinct colours, which are rare once a picture is four times larger
constexpr int kSteps[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

struct Ends {
    int v[2][4];  // 0 to 255, the low bit the same in all four
};

Ends Quantize(const float a[4], const float b[4], bool opaque) {
    Ends e{};
    for (int i = 0; i < 2; i++) {
        const float* from = i ? b : a;
        float best = 1e30f;
        for (int low = opaque ? 1 : 0; low < 2; low++) {
            int v[4];
            float error = 0;
            for (int c = 0; c < 4; c++) {
                v[c] = std::clamp(int(std::lround((from[c] - float(low)) / 2)), 0, 127) * 2 + low;
                error += (float(v[c]) - from[c]) * (float(v[c]) - from[c]);
            }
            if (low && from[3] < 0.5f) continue;  // no alpha stays none
            if (error >= best) continue;
            best = error;
            std::memcpy(e.v[i], v, sizeof(v));
        }
    }
    return e;
}

// the nearest step for each pixel, and the block's error
int Assign(const uint8_t px[16][4], const Ends& e, int index[16]) {
    int colour[16][4], total = 0;
    for (int s = 0; s < 16; s++)
        for (int c = 0; c < 4; c++) colour[s][c] = ((64 - kSteps[s]) * e.v[0][c] + kSteps[s] * e.v[1][c] + 32) >> 6;
    int d[4], length = 0;
    for (int c = 0; c < 4; c++) {
        d[c] = e.v[1][c] - e.v[0][c];
        length += d[c] * d[c];
    }
    for (int i = 0; i < 16; i++) {
        int guess = 0, best = INT_MAX;
        if (length) {
            int dot = 0;
            for (int c = 0; c < 4; c++) dot += (px[i][c] - e.v[0][c]) * d[c];
            guess = std::clamp(int(std::lround(float(dot) / float(length) * 15)), 0, 15);
        }
        for (int s = std::max(guess - 1, 0); s <= std::min(guess + 1, 15); s++) {
            int error = 0;
            for (int c = 0; c < 4; c++) error += (px[i][c] - colour[s][c]) * (px[i][c] - colour[s][c]);
            if (error >= best) continue;
            best = error;
            index[i] = s;
        }
        total += best;
    }
    return total;
}

// the end colours that suit the chosen steps best (least squares)
bool Fit(const uint8_t px[16][4], const int index[16], float a[4], float b[4]) {
    float aa = 0, ab = 0, bb = 0, pa[4] = {}, pb[4] = {};
    for (int i = 0; i < 16; i++) {
        float t = float(kSteps[index[i]]) / 64, s = 1 - t;
        aa += s * s;
        ab += s * t;
        bb += t * t;
        for (int c = 0; c < 4; c++) {
            pa[c] += s * px[i][c];
            pb[c] += t * px[i][c];
        }
    }
    float det = aa * bb - ab * ab;
    if (det < 1e-3f) return false;
    for (int c = 0; c < 4; c++) {
        a[c] = std::clamp((bb * pa[c] - ab * pb[c]) / det, 0.0f, 255.0f);
        b[c] = std::clamp((aa * pb[c] - ab * pa[c]) / det, 0.0f, 255.0f);
    }
    return true;
}

// half the size, each pixel the average of four
Picture Half(const Picture& p) {
    Picture out{std::max(p.width / 2, 1), std::max(p.height / 2, 1), {}};
    out.px.reserve(size_t(out.width) * out.height);
    for (int y = 0; y < out.height; y++)
        for (int x = 0; x < out.width; x++) {
            uint32_t sum[4] = {2, 2, 2, 2}, c = 0;
            for (int k = 0; k < 4; k++) {
                uint32_t v = p.px[size_t(std::min(y * 2 + k / 2, p.height - 1)) * p.width + std::min(x * 2 + k % 2, p.width - 1)];
                for (int i = 0; i < 4; i++) sum[i] += v >> (8 * i) & 255;
            }
            for (int i = 0; i < 4; i++) c |= sum[i] / 4 << (8 * i);
            out.px.push_back(c);
        }
    return out;
}

// ---- PNG

using Microsoft::WRL::ComPtr;

ComPtr<IWICImagingFactory> Wic() {
    ComPtr<IWICImagingFactory> wic;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
    return wic;
}

struct Com {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Com() {
        if (SUCCEEDED(hr)) CoUninitialize();
    }
};

// ---- the install

// each number below count once, on half of the CPU's threads and out of the way of other programs
void Parallel(size_t count, const std::function<void(size_t)>& job) {
    std::atomic<size_t> next{0};
    std::vector<std::thread> threads;
    size_t wanted = std::clamp<size_t>(std::thread::hardware_concurrency() / 2, 1, 8);
    for (size_t t = 0; t < std::min(wanted, count); t++)
        threads.emplace_back([&] {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            Com com;
            for (size_t i; (i = next++) < count;) job(i);
        });
    for (auto& t : threads) t.join();
}

bool Stopped(Work& work, std::string& error) {
    if (work.Cancelled()) error = "Stopped.";
    return work.Cancelled();
}

// the 16 digit key in a replacement's name, as the game finds it
uint64_t KeyInName(const std::string& stem) {
    std::istringstream parts(stem);
    for (std::string part; std::getline(parts, part, '_');)
        if (part.size() == 16 && part.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos) return std::strtoull(part.c_str(), nullptr, 16);
    return 0;
}

std::string KeyText(uint64_t key) {
    char text[17];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(key));
    return text;
}

struct Entry {
    uint64_t hash = 0;
    std::string name;
};
struct Manifest {
    Detail detail = Detail::Lines1440;
    bool turned_on = false;  // the install switched the game's setting on
    std::vector<Entry> files;
};

bool ReadManifest(const fs::path& folder, Manifest& m) {
    std::string text, line, word;
    if (!ReadFile(folder / kManifest, text)) return false;
    std::istringstream lines(text);
    if (!std::getline(lines, line)) return false;
    if (line == kManifestHeads[1]) m.detail = Detail::Lines2160;
    else if (line != kManifestHeads[0]) return false;
    if (!(lines >> word >> m.turned_on) || word != "turned_on") return false;
    for (Entry e; lines >> word >> e.name;) {
        e.hash = std::strtoull(word.c_str(), nullptr, 16);
        // only names this launcher gives: the file must not lead anywhere else
        if (KeyInName(e.name.substr(0, e.name.find('.'))) && e.name.find_first_of("\\/:") == std::string::npos) m.files.push_back(e);
    }
    return true;
}

const settings::Row& ReplacementRow() {
    for (const settings::Row& row : settings::Rows())
        if (std::string_view(row.key) == "custom_textures") return row;
    std::abort();
}

}  // namespace

// ---- reading

uint64_t Key(const Texture& t) {
    uint32_t shape[] = {t.format, uint32_t(t.width), uint32_t(t.height)};
    uint64_t key = Hash(t.data.data(), t.data.size(), Hash(shape, sizeof(shape)));
    if (!t.palette.empty()) key = Hash(t.palette.data(), t.palette.size() * 4, key);
    return key ? key : 1;
}

std::string FileName(const Texture& t) {
    const char* format = t.format == kP8 ? "P8" : t.format == kA1R5G5B5 ? "A1R5G5B5" : "A8R8G8B8";
    return std::to_string(t.width) + "x" + std::to_string(t.height) + "_" + KeyText(Key(t)) + "_" + format + ".dds";
}

// Measured in the game at 3840x2160 (docs/hd_textures.md)
int Factor(const Texture& t, Detail detail) {
    return detail == Detail::Lines2160 && std::max(t.width, t.height) * 2 * kScale <= kMaxMade ? 2 * kScale : kScale;
}

Picture Decode(const Texture& t) {
    Picture p{t.width, t.height, std::vector<uint32_t>(size_t(t.width) * t.height)};
    std::vector<uint32_t> order = Order(t.width, t.height);
    for (size_t i = 0; i < p.px.size(); i++) {
        if (t.format == kP8) {
            p.px[i] = SwapRedBlue(t.palette[uint8_t(t.data[order[i]])]);
        } else if (t.format == kA1R5G5B5) {
            uint16_t v;
            std::memcpy(&v, &t.data[size_t(order[i]) * 2], 2);
            auto wide = [&](int shift) { return uint32_t(v >> shift & 31) * 255 / 31; };
            p.px[i] = wide(10) | wide(5) << 8 | wide(0) << 16 | (v & 0x8000 ? 0xFF000000 : 0);
        } else {
            uint32_t v;
            std::memcpy(&v, &t.data[size_t(order[i]) * 4], 4);
            p.px[i] = SwapRedBlue(v);
        }
    }
    return p;
}

void AddTga(const std::string& name, const std::string& d, Textures& out) {
    // the port draws the controllers' buttons itself (src/common/button_art.h)
    if (name.starts_with("xbox_buttons_") || name.starts_with("ps2_buttons_")) return;
    // id size, palette or not, kind, u16 first colour, u16 colours, u8 bits a colour, i16 x, y, u16 w, h, u8 bits, flags
    uint16_t colours, w, h;
    if (d.size() < 18 || !Get(d, 5, colours) || !Get(d, 12, w) || !Get(d, 14, h)) return;
    int kind = d[2], bits = uint8_t(d[16]), colour_bits = d[1] ? uint8_t(d[7]) : 0;
    if ((kind != 1 && kind != 2 && kind != 3) || d[3] || d[4] || !w || !h || w > kMaxSide || h > kMaxSide) return;
    size_t palette = 18 + size_t(uint8_t(d[0])), pixels = palette + size_t(colours) * colour_bits / 8, count = size_t(w) * h;
    if (d.size() < pixels + count * bits / 8) return;
    const uint8_t* from = reinterpret_cast<const uint8_t*>(d.data());
    // the game puts others into the next power of two, with zeros around them
    int wide = 1, high = 1;
    while (wide < w) wide *= 2;
    while (high < h) high *= 2;
    Texture t{name, kA8R8G8B8, wide, high, false, {}, {}};
    if (bits == 8 && kind != 2) {
        if (kind == 1 && (colours != 256 || (colour_bits != 24 && colour_bits != 32))) return;
        t.format = kP8;
        t.palette.resize(256);
        for (uint32_t i = 0; i < 256; i++) {
            const uint8_t* c = from + palette + i * colour_bits / 8;
            if (kind == 3) t.palette[i] = 0xFF000000 | i * 0x010101;
            else t.palette[i] = uint32_t(c[0] | c[1] << 8 | c[2] << 16) | (colour_bits == 32 ? uint32_t(c[3]) : 255u) << 24;
        }
    } else if (bits == 16 && kind == 2) {
        t.format = kA1R5G5B5;
    } else if (kind != 2 || (bits != 24 && bits != 32)) {
        return;
    }
    int size = bits == 24 ? 4 : bits / 8;
    std::string rows(size_t(wide) * high * size, '\0');
    bool down = d[17] & 0x20;  // else the bottom row comes first
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const uint8_t* c = from + pixels + (size_t(down ? y : h - 1 - y) * w + x) * bits / 8;
            char* to = &rows[(size_t(y) * wide + x) * size];
            to[size - 1] = char(255);
            std::memcpy(to, c, size_t(bits) / 8);
        }
    t.data = Swizzle(rows.data(), wide, high, size);
    Add(std::move(t), out);
}

// The layout is with look::ReadFont. Each page of letters is a texture, white with the byte as its alpha
void AddFont(const std::string& name, const std::string& d, Textures& out) {
    constexpr int kPageW = 128, kPageH = 64;
    uint32_t title;
    uint16_t glyphs, kernings, pages;
    if (!Get(d, 4, title) || title > 256) return;
    size_t at = 8 + size_t(title) + 1 + 92 + 1;
    if (!Get(d, at, glyphs) || !Get(d, at + 2, kernings) || !Get(d, at + 4, pages)) return;
    at += 6 + size_t(glyphs) * 13 + size_t(kernings) * 6;
    for (int i = 0; i < pages; i++, at += kPageW * kPageH) {
        if (at > d.size() || d.size() - at < kPageW * kPageH) return;
        Texture t{name, kP8, kPageW, kPageH, false, Swizzle(&d[at], kPageW, kPageH, 1), std::vector<uint32_t>(256)};
        for (uint32_t k = 0; k < 256; k++) t.palette[k] = k << 24 | 0xFFFFFF;
        Add(std::move(t), out);
    }
}

void Find(const std::string& d, Textures& out) {
    auto each = [&](std::string_view tag, auto&& use) {
        std::boyer_moore_horspool_searcher search(tag.begin(), tag.end());
        for (auto p = d.begin(); (p = std::search(p, d.end(), search)) != d.end(); p++) use(size_t(p - d.begin()));
    };
    each("OTS", [&](size_t at) {
        if (at + 5 <= d.size() && d[at + 3] >= 1 && d[at + 3] <= 4 && !d[at + 4]) AddMesh(d, at, out);
    });
    for (std::string_view end : {std::string_view(".tga\0", 5), std::string_view(".TGA\0", 5)})
        each(end, [&](size_t at) { AddNamedTga(d, at + 4, out); });
    each("XETR", [&](size_t at) { AddOneTga(d, at, out); });
}

bool ReadGame(const source::Check& good, Textures& out, Work& work, std::string& error) {
    if (good.verdict != source::Verdict::Good) {
        error = good.message;
        return false;
    }
    struct File {
        std::string path;  // below the game's media folder
        uint64_t size;
    };
    std::vector<File> files;
    kernel::Disc disc;
    if (good.iso && !disc.Open(good.path, error)) return false;
    auto wanted = [](const std::string& name) {
        std::string low = Lower(name);
        return low.ends_with(".clf") || low.ends_with(".orf") || low.ends_with(".tga") || low.ends_with(".off") || low.ends_with(".rad");
    };
    for (std::string folder : {"clf\\", "orf\\", "rad\\", "tga\\", "off\\"}) {
        if (good.iso) {
            const auto* dir = disc.Find(kMedia + folder.substr(0, folder.size() - 1));
            for (size_t i = 0; dir && i < dir->children.size(); i++)
                if (const auto& e = dir->children[i]; !e.dir && wanted(e.name)) files.push_back({folder + e.name, e.size});
        } else {
            std::error_code ec;
            for (auto& e : fs::directory_iterator(good.path / kMedia / folder, ec))
                if (std::string name = Utf8(e.path().filename()); wanted(name)) files.push_back({folder + name, e.file_size(ec)});
        }
    }
    uint64_t done = 0, total = 0;
    for (const File& f : files) total += f.size;
    for (const File& f : files) {
        if (Stopped(work, error)) return false;
        std::string data;
        std::vector<uint8_t> bytes;
        bool ok = good.iso ? disc.Load(kMedia + f.path, bytes) : ReadFile(good.path / kMedia / Wide(f.path), data);
        if (!ok) {
            error = f.path + " could not be read from your copy of the game.";
            return false;
        }
        if (good.iso) data.assign(bytes.begin(), bytes.end());
        if (f.path.starts_with("tga")) AddTga(f.path.substr(4), data, out);
        else if (f.path.starts_with("off")) AddFont(f.path.substr(4), data, out);
        else Find(data, out);
        work.Report(done += f.size, total);
    }
    if (!out.empty()) return true;
    error = "No textures were found in your copy of the game.";
    return false;
}

// ---- upscaling

bool Worth(const Picture& p) {
    if (std::min(p.width, p.height) < 16) return false;
    // shrunk to half and enlarged again: what is still the same has no detail that could become sharper
    Picture half = Half(p);
    double sum = 0;
    for (int y = 0; y < p.height; y++)
        for (int x = 0; x < p.width; x++) {
            // between the four nearest
            float u = std::max((x + 0.5f) / 2 - 0.5f, 0.0f), v = std::max((y + 0.5f) / 2 - 0.5f, 0.0f);
            int x0 = int(u), y0 = int(v), x1 = std::min(x0 + 1, half.width - 1), y1 = std::min(y0 + 1, half.height - 1);
            for (int c = 0; c < 32; c += 8) {
                auto at = [&](int i, int k) { return float(half.px[size_t(k) * half.width + i] >> c & 255); };
                float top = at(x0, y0) + (at(x1, y0) - at(x0, y0)) * (u - x0), low = at(x0, y1) + (at(x1, y1) - at(x0, y1)) * (u - x0);
                float d = top + (low - top) * (v - y0) - float(p.px[size_t(y) * p.width + x] >> c & 255);
                sum += d * d;
            }
        }
    return std::sqrt(sum / double(p.px.size() * 4)) >= 1.5;  // plain gradients are below and get lines at their edges
}

Input Prepare(const Picture& p) {
    bool repeat_x = Repeats(p, true), repeat_y = Repeats(p, false);
    Picture colour = p, alpha = p;
    for (uint32_t& c : colour.px) c |= 0xFF000000;
    for (uint32_t& c : alpha.px) c = 0xFF000000 | (c >> 24) * 0x010101;
    auto one = [](const Picture& q) { return std::all_of(q.px.begin(), q.px.end(), [&](uint32_t c) { return c == q.px[0]; }); };
    Input in;
    if (!one(colour)) in.colour = Border(colour, repeat_x, repeat_y);
    if (!one(alpha)) in.alpha = Border(alpha, repeat_x, repeat_y);
    return in;
}

bool Correct(const Texture& t, const Picture& original, const Input& in, Input& made, int scale, bool again) {
    auto part = [&](const Picture& before, Picture& big, bool grain, bool alpha) {
        if (before.px.empty()) return true;
        if (big.width != before.width * scale || big.height != before.height * scale) return false;
        Planes have = ToPlanes(before), now = ToPlanes(big);
        // a graphics driver in trouble returns black or noise
        float off = Difference(have, Shrink(now, scale));
        if (off > 24) return false;
        // glows and small letters come out too hard and too bright, which the same step puts right
        Range range(have);
        if (grain && again) KeepFiner(have, now), LimitNewDetail(have, now, 0.1);
        else if (grain || off > 5) RestoreGrain(have, now, grain ? nullptr : &range);
        // the plain enlargement is a little soft, so the original's own grain is made up for once more
        if (!alpha && !(grain && again) && LimitNewDetail(have, now, grain ? 0.2 : 0.35)) RestoreGrain(have, now, grain ? nullptr : &range);
        // Empty must stay empty: the health bar draws one picture solid wherever its alpha is not 0
        if (alpha) range.Keep(now);
        for (size_t i = 0; i < big.px.size(); i++) {
            const float* v = &now.v[i * 3];
            const float grey = (v[0] + v[1] + v[2]) / 3;
            uint32_t c = 0xFF000000;
            for (int k = 0; k < 3; k++) c |= uint32_t(std::clamp((alpha ? grey : v[k]) + 0.5f, 0.0f, 255.0f)) << (8 * k);
            big.px[i] = c;
        }
        return true;
    };
    return part(in.colour, made.colour, t.level && NearlyGrey(original), false) && part(in.alpha, made.alpha, false, true);
}

Input Shrink(const Input& made, int by) {
    Input out = made;
    for (Picture* p : {&out.colour, &out.alpha})
        for (int left = by; left > 1 && !p->px.empty(); left /= 2) *p = Half(*p);
    return out;
}

void KeepEmpty(const Input& original, Input& made, int scale) {
    if (original.alpha.px.empty() || made.alpha.px.empty()) return;
    Planes now = ToPlanes(made.alpha);
    Range(ToPlanes(original.alpha)).Keep(now);
    for (size_t i = 0; i < made.alpha.px.size(); i++) made.alpha.px[i] = 0xFF000000 | uint32_t(now.v[i * 3] + 0.5f) * 0x010101;
}

Input Again(const Input& made) { return Shrink(made, kScale / kMiddle); }

Picture Join(const Picture& original, const Input& made, int scale) {
    Picture out{original.width * scale, original.height * scale, {}};
    out.px.assign(size_t(out.width) * out.height, original.px[0]);
    for (int y = 0; y < out.height; y++)
        for (int x = 0; x < out.width; x++) {
            uint32_t& to = out.px[size_t(y) * out.width + x];
            auto at = [&](const Picture& p) { return p.px[size_t(y + kBorder * scale) * p.width + x + kBorder * scale]; };
            if (!made.colour.px.empty()) to = (to & 0xFF000000) | (at(made.colour) & 0x00FFFFFF);
            if (!made.alpha.px.empty()) to = (to & 0x00FFFFFF) | at(made.alpha) << 24;
        }
    return out;
}

void EncodeBlock(const uint32_t px[16], uint8_t out[16]) {
    uint8_t v[16][4];
    std::memcpy(v, px, sizeof(v));
    float mean[4] = {}, cov[4][4] = {};
    bool opaque = true;
    for (auto& p : v) {
        opaque &= p[3] == 255;
        for (int c = 0; c < 4; c++) mean[c] += p[c] / 16.0f;
    }
    for (auto& p : v)
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++) cov[i][j] += (p[i] - mean[i]) * (p[j] - mean[j]);
    // the direction the colours spread in, by repeated multiplication
    int widest = 0;
    for (int c = 1; c < 4; c++)
        if (cov[c][c] > cov[widest][widest]) widest = c;
    float axis[4];
    std::memcpy(axis, cov[widest], sizeof(axis));
    for (int round = 0; round < 6; round++) {
        float next[4] = {}, largest = 1e-6f;
        for (int i = 0; i < 4; i++) {
            for (int j = 0; j < 4; j++) next[i] += cov[i][j] * axis[j];
            largest = std::max(largest, std::abs(next[i]));
        }
        for (int i = 0; i < 4; i++) axis[i] = next[i] / largest;
    }
    float length = 0, low = 0, high = 0, a[4], b[4];
    for (float x : axis) length += x * x;
    for (auto& p : v) {
        float dot = 0;
        for (int c = 0; c < 4; c++) dot += (p[c] - mean[c]) * axis[c];
        if (length > 1e-6f) dot /= length;
        low = std::min(low, dot);
        high = std::max(high, dot);
    }
    for (int c = 0; c < 4; c++) {
        a[c] = std::clamp(mean[c] + axis[c] * low, 0.0f, 255.0f);
        b[c] = std::clamp(mean[c] + axis[c] * high, 0.0f, 255.0f);
    }
    Ends best = Quantize(a, b, opaque);
    int index[16], error = Assign(v, best, index);
    for (int round = 0; round < 2 && error && Fit(v, index, a, b); round++) {
        Ends e = Quantize(a, b, opaque);
        int again[16], now = Assign(v, e, again);
        if (now >= error) break;
        error = now;
        best = e;
        std::memcpy(index, again, sizeof(index));
    }
    // the first index has only 3 bits, so it must be in the lower half
    if (index[0] >= 8) {
        std::swap(best.v[0], best.v[1]);
        for (int& i : index) i = 15 - i;
    }
    uint64_t bits[2] = {};
    int at = 0;
    auto put = [&](uint32_t value, int count) {
        for (int i = 0; i < count; i++, at++) bits[at / 64] |= uint64_t(value >> i & 1) << (at % 64);
    };
    put(1 << 6, 7);
    for (int c = 0; c < 4; c++)
        for (int i = 0; i < 2; i++) put(uint32_t(best.v[i][c]) >> 1, 7);
    for (int i = 0; i < 2; i++) put(best.v[i][0] & 1, 1);
    for (int i = 0; i < 16; i++) put(uint32_t(index[i]), i ? 4 : 3);
    std::memcpy(out, bits, 16);
}

std::string Dds(const Picture& p, uint32_t most) {
    uint32_t levels = 1;
    while (levels < most && std::max(p.width, p.height) >> levels) levels++;
    uint32_t head[37] = {};
    head[0] = 0x20534444;  // "DDS ", then DDS_HEADER and DDS_HEADER_DXT10
    head[1] = 124;
    head[2] = 0x000A1007;  // caps, height, width, pixel format, mipmaps, size
    head[3] = uint32_t(p.height);
    head[4] = uint32_t(p.width);
    head[5] = uint32_t(p.width / 4) * uint32_t(p.height / 4) * 16;
    head[7] = levels;
    head[19] = 32;
    head[20] = 4;           // the format is in the four letters
    head[21] = 0x30315844;  // "DX10"
    head[27] = 0x00401008;  // a texture with mipmaps
    head[32] = 98;          // DXGI_FORMAT_BC7_UNORM
    head[33] = 3;           // a 2D texture
    head[35] = 1;
    std::string out(reinterpret_cast<const char*>(head), sizeof(head));
    Picture level = p;
    for (uint32_t l = 0; l < levels; l++) {
        if (l) level = Half(level);
        for (int y = 0; y < level.height; y += 4)
            for (int x = 0; x < level.width; x += 4) {
                uint32_t px[16];
                for (int i = 0; i < 16; i++)
                    px[i] = level.px[size_t(std::min(y + i / 4, level.height - 1)) * level.width + std::min(x + i % 4, level.width - 1)];
                uint8_t block[16];
                EncodeBlock(px, block);
                out.append(reinterpret_cast<const char*>(block), 16);
            }
    }
    return out;
}

bool SavePng(const fs::path& path, const Picture& p) {
    ComPtr<IWICImagingFactory> wic = Wic();
    ComPtr<IWICStream> file;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    std::vector<uint8_t> rows;
    rows.reserve(p.px.size() * 3);
    for (uint32_t c : p.px)
        for (int i = 16; i >= 0; i -= 8) rows.push_back(uint8_t(c >> i));  // B G R
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    return wic && SUCCEEDED(wic->CreateStream(&file)) && SUCCEEDED(file->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
           SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
           SUCCEEDED(encoder->Initialize(file.Get(), WICBitmapEncoderNoCache)) && SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) &&
           SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->SetSize(UINT(p.width), UINT(p.height))) &&
           SUCCEEDED(frame->SetPixelFormat(&format)) && format == GUID_WICPixelFormat24bppBGR &&
           SUCCEEDED(frame->WritePixels(UINT(p.height), UINT(p.width * 3), UINT(rows.size()), rows.data())) &&
           SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
}

bool LoadPng(const fs::path& path, Picture& p) {
    ComPtr<IWICImagingFactory> wic = Wic();
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapSource> rgba;
    UINT w = 0, h = 0;
    if (!wic || FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(WICConvertBitmapSource(GUID_WICPixelFormat32bppRGBA, frame.Get(), &rgba)) ||
        FAILED(rgba->GetSize(&w, &h)) || !w || !h || w > 16384 || h > 16384)
        return false;
    p = {int(w), int(h), std::vector<uint32_t>(size_t(w) * h)};
    return SUCCEEDED(rgba->CopyPixels(nullptr, w * 4, UINT(p.px.size() * 4), reinterpret_cast<BYTE*>(p.px.data())));
}

// ---- the component

HdTextures::Tool HdTextures::Official() {
    // Real-ESRGAN's own release; the SHA-256 is of the file checked for this version of the launcher
    return {"https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/realesrgan-ncnn-vulkan-20220424-windows.zip",
            "abc02804e17982a3be33675e4d471e91ea374e65b70167abc09e31acb412802d", 45474481};
}

HdTextures::HdTextures(fs::path exe_dir, Tool tool, Upscaler upscaler, Reader reader)
    : exe_dir_(std::move(exe_dir)), tool_(std::move(tool)), upscaler_(std::move(upscaler)), reader_(std::move(reader)) {
    // of an install that was cut off with the launcher; only one launcher runs in a folder
    std::error_code ec;
    if (fs::exists(WorkFolder(), ec)) fs::remove_all(WorkFolder(), ec);
    EndSwap();
}

// the last name in the folder: the game takes the first file with a texture's key, so the player's own come first
fs::path HdTextures::Folder() const { return exe_dir_ / "textures" / "replacement" / "~hd"; }
fs::path HdTextures::OldFolder() const { return exe_dir_ / "textures" / "replacement" / "~hd_old"; }
fs::path HdTextures::WorkFolder() const { return exe_dir_ / "textures" / "hd_work"; }

std::string HdTextures::Description() const {
    return "Sharper textures for models, levels, effects, menus and letters. They are made on this PC "
           "from your own copy of the game: the launcher downloads the free program Real-ESRGAN (" + SizeText(tool_.bytes) +
           ") from GitHub, runs it on your graphics card and deletes it again. Your own replacement textures stay in use.";
}

uint64_t HdTextures::DiskBytes() const { return kBytes[size_t(detail_)]; }

std::vector<Component::Size> HdTextures::Sizes() const {
    return {{"1440p", "Four times the size of the originals. For screens up to 2560x1440 and graphics cards with less than 6 GB of memory."},
            {"4K", "Up to eight times the size of the originals. For a 4K screen."}};
}

void HdTextures::Pick(int size) {
    detail_ = Detail(size);
    picked_ = true;
}

int HdTextures::Suits(uint64_t memory, uint32_t lines) const {
    // cards call 5.9 GB six
    return int(lines > 1440 && memory >= (11ull << 30) / 2 ? Detail::Lines2160 : Detail::Lines1440);
}

void HdTextures::Suggest(int size) {
    // the finer set also looks right on a smaller screen, so nobody is asked to go back
    if (!picked_) detail_ = std::max(Detail(size), installed_.value_or(Detail::Lines1440));
}

bool HdTextures::Installed() {
    Manifest m;
    installed_.reset();
    if (ReadManifest(Folder(), m)) installed_ = m.detail;
    if (installed_ == Detail::Lines2160 && !picked_) detail_ = *installed_;
    return installed_.has_value();
}

std::string HdTextures::Update() {
    if (!installed_ || *installed_ == detail_) return {};
    if (detail_ == Detail::Lines2160)
        return "The set for 1440p is installed. Update makes the finer one for 4K. The old one stays in use until the new one is done.";
    return "The set for 4K is installed. Update makes the smaller one for 1440p in its place.";
}

// Cut off while a new set took the place of the old one: what is there of the new one is whole
void HdTextures::EndSwap() {
    std::error_code ec;
    Manifest m;
    if (!fs::exists(OldFolder() / kManifest, ec)) return;
    if (!fs::exists(Folder(), ec)) {
        fs::rename(OldFolder(), Folder(), ec);
    } else if (ReadManifest(Folder(), m)) {
        Work work;
        std::string ignored;
        RemoveFiles(OldFolder(), work, ignored);  // what is in use goes the next time
    }
}

// asked every frame
std::string HdTextures::Blocker() {
    uint64_t now = GetTickCount64();
    if (checked_ && now - checked_ < 1000) return blocker_;
    checked_ = now;
    wchar_t system[MAX_PATH] = L"";
    GetSystemDirectoryW(system, MAX_PATH);
    std::error_code ec;
    if (!reader_ && source::FindAssets(exe_dir_).empty()) blocker_ = "Set up your copy of the game first.";
    else if (launch::Running(exe_dir_)) blocker_ = "Close the game first.";
    else if (!upscaler_ && !fs::exists(fs::path(system) / "vulkan-1.dll", ec)) blocker_ = "This needs a graphics card with Vulkan and its current driver.";
    else blocker_.clear();
    return blocker_;
}

bool HdTextures::GetTool(Work& work, std::string& error) {
    fs::path zip = WorkFolder() / "tool.zip", folder = WorkFolder() / "tool";
    work.Step("Downloading Real-ESRGAN");
    if (!DownloadVerified({tool_.url, tool_.sha256, tool_.bytes, zip}, work, error)) return false;
    work.Step("Unpacking Real-ESRGAN");
    std::error_code ec;
    fs::create_directories(folder, ec);
    wchar_t system[MAX_PATH] = L"";
    GetSystemDirectoryW(system, MAX_PATH);
    RunResult r;
    bool ok = Run(fs::path(system) / "tar.exe", L"-xf ..\\tool.zip", folder, r, 300000, [&] { return work.Cancelled(); }) && r.code == 0;
    if (Stopped(work, error)) return false;
    if (!ok) {
        error = "Real-ESRGAN could not be unpacked. " + r.output;
        return false;
    }
    fs::remove(zip, ec);
    fs::path exe = folder / "realesrgan-ncnn-vulkan.exe";
    upscaler_ = [exe, folder](const fs::path& in, const fs::path& out, Work& w, const std::function<void(size_t)>& done, std::string& why) {
        RunResult result;
        std::wstring args = L"-i " + QuoteArg(in.wstring()) + L" -o " + QuoteArg(out.wstring()) + L" -n realesrgan-x4plus -s 4 -f png";
        bool ran = Run(exe, args, folder, result, 3600000, [&] {
            std::error_code e;
            done(size_t(std::distance(fs::directory_iterator(out, e), fs::directory_iterator())));
            return w.Cancelled();
        });
        if (Stopped(w, why)) return false;
        if (ran && result.code == 0) return true;
        why = "Real-ESRGAN did not run. It needs a graphics card with Vulkan and its current driver. " +
              result.output.substr(0, result.output.find('\n'));
        return false;
    };
    return true;
}

bool HdTextures::Make(Work& work, std::string& error) {
    std::error_code ec;
    fs::path made = WorkFolder() / "new", pack = exe_dir_ / "textures" / "replacement";
    const Detail detail = detail_;
    Manifest before;
    const bool there = ReadManifest(Folder(), before);
    TomlFile config(exe_dir_ / "settings.toml");
    if (!config.Broken().empty()) {
        error = "settings.toml cannot be read, " + config.Broken();
        return false;
    }
    if (there && before.detail == detail) {
        error = "This set is already there.";
        return false;
    }
    for (const fs::path& folder : {there ? fs::path() : Folder(), OldFolder()})
        if (!folder.empty() && fs::exists(folder, ec)) {
            error = Utf8(folder) + " is in the way: it has files that are not from here. Move or rename it.";
            return false;
        }
    const uint64_t room = kRoom[size_t(detail)];
    if (uint64_t free = FreeSpace(exe_dir_); free < room) {
        error = "Not enough space: this needs " + SizeText(room) + " while it works and " + SizeText(free) + " is free.";
        return false;
    }
    fs::create_directories(made, ec);
    if (ec) {
        error = "Could not make the folder " + Utf8(made) + ": " + LastErrorText(uint32_t(ec.value()));
        return false;
    }
    // the game first, so nothing is downloaded for a copy that cannot be used
    work.Step("Reading the game's textures");
    Textures found;
    if (!(reader_ ? reader_(found, work, error) : ReadGame(source::Current(exe_dir_), found, work, error))) return false;
    if (!upscaler_ && !GetTool(work, error)) return false;

    // what the player already replaced is left out
    std::set<uint64_t> own;
    std::map<std::string, uint64_t> ours;  // of the set this one replaces
    for (const Entry& e : before.files) ours[e.name] = e.hash;
    for (fs::recursive_directory_iterator it(pack, ec), end; !ec && it != end; it.increment(ec)) {
        std::string type = Lower(Utf8(it->path().extension()));
        if (type != ".dds" && type != ".png") continue;
        if (auto e = ours.find(Utf8(it->path().filename())); e != ours.end() && it->path().parent_path() == Folder()) {
            std::string data;
            if (ReadFile(it->path(), data) && Hash(data.data(), data.size()) == e->second) continue;
        }
        own.insert(KeyInName(Utf8(it->path().stem())));
    }
    struct Item {
        const Texture* texture;
        Picture picture;
        Input input, made;
        int scale = kScale;
        bool good = true;
    };
    std::vector<Item> items;
    for (auto& [key, t] : found) {
        Picture p = Decode(t);
        if (!own.count(key) && Worth(p)) items.push_back({&t, std::move(p), {}, {}, Factor(t, detail)});
    }

    work.Step("Making the HD textures");
    std::vector<Entry> files(items.size());
    std::atomic<size_t> written{0}, broken{0};
    std::atomic<bool> disk{true};
    std::mutex heavy;
    for (size_t first = 0; first < items.size(); first += kBatch) {
        if (Stopped(work, error)) return false;
        const size_t count = std::min(kBatch, items.size() - first);
        fs::path batch = WorkFolder() / ("batch" + std::to_string(first / kBatch));
        // Every picture that wants it through the upscaler: once, and those eight times larger once more. from, to: how far
        // the batch is then, in hundredths
        auto pass = [&](const char* name, int scale, size_t from, size_t to) {
            const bool again = scale > kScale;
            fs::path in = batch / name / "in", out = batch / name / "out";
            fs::create_directories(in, ec);
            fs::create_directories(out, ec);
            auto path = [&](const fs::path& folder, size_t i, const char* part) { return folder / (std::to_string(i) + part + ".png"); };
            std::atomic<size_t> pictures{0};
            Parallel(count, [&](size_t i) {
                Item& item = items[first + i];
                if (!item.good || item.scale < scale) return;
                if (!again) item.input = Prepare(item.picture);
                const Input halved = again ? Again(item.made) : Input{};
                const Input& give = again ? halved : item.input;
                for (auto [p, part] : {std::pair{&give.colour, "c"}, std::pair{&give.alpha, "a"}}) {
                    if (p->px.empty()) continue;
                    if (!SavePng(path(in, i, part), *p)) disk = false;
                    pictures++;
                }
            });
            if (!disk || !pictures) return true;
            auto done = [&](size_t n) {
                size_t part = from + std::min<size_t>(n, pictures) * (to - from) / pictures;
                work.Report(first * 100 + count * part, items.size() * 100);
            };
            if (!upscaler_(in, out, work, done, error)) return false;
            Parallel(count, [&](size_t i) {
                Item& item = items[first + i];
                if (work.Cancelled() || !item.good || item.scale < scale) return;
                std::unique_lock alone(heavy, std::defer_lock);
                if (item.picture.px.size() * size_t(scale * scale) > kHeavy) alone.lock();
                Input made;
                if (!item.input.colour.px.empty()) LoadPng(path(out, i, "c"), made.colour);
                if (!item.input.alpha.px.empty()) LoadPng(path(out, i, "a"), made.alpha);
                if (again) made = Shrink(made, kMiddle * kScale / scale);
                // Against the first result, not the original: that one's own pixels are 8 wide here and would show as blotches
                const bool good = again ? Correct(*item.texture, item.picture, item.made, made, scale / kScale, true) : Correct(*item.texture, item.picture, item.input, made, scale);
                if (!good && again) {  // thin webs come out too different: the first result is good
                    item.scale = kScale;
                    return;
                }
                item.good = good;
                if (again) KeepEmpty(item.input, made, scale);
                item.made = std::move(made);
            });
            fs::remove_all(batch / name, ec);
            return true;
        };
        const bool twice = detail == Detail::Lines2160;
        if (!pass("1", kScale, 0, twice ? 20 : 90) || (twice && !pass("2", 2 * kScale, 25, 85))) return false;
        Parallel(disk ? count : 0, [&](size_t i) {
            Item& item = items[first + i];
            if (work.Cancelled()) return;
            if (!item.good) {
                broken++;  // the game keeps its own
                return;
            }
            // Menu and effect pictures down to the original's size only: smaller ones would spread a little alpha into the
            // empty parts
            const uint32_t levels = item.texture->level ? 99 : item.scale == kScale ? 3 : 4;
            std::string bytes = Dds(Join(item.picture, item.made, item.scale), levels), why;
            Entry& e = files[first + i];
            e.name = FileName(*item.texture);
            e.hash = Hash(bytes.data(), bytes.size());
            if (!WriteFileAtomic(made / e.name, bytes, why)) disk = false;
            item = {};
            written++;
        });
        if (Stopped(work, error)) return false;
        if (!disk) {
            error = "The textures could not be written. Is the drive full?";
            return false;
        }
        fs::remove_all(batch, ec);
        work.Report((first + count) * 100, items.size() * 100);
    }
    if (broken * 20 > items.size() || !written) {
        error = "Real-ESRGAN returned broken pictures. A newer graphics driver may help.";
        return false;
    }

    Manifest m;
    m.detail = detail;
    const bool off = !settings::Flag(config.Table(), ReplacementRow());
    m.turned_on = off || before.turned_on;
    std::string text = std::string(kManifestHeads[size_t(detail)]) + "\nturned_on " + (m.turned_on ? "1" : "0") + "\n";
    for (const Entry& e : files)
        if (!e.name.empty()) text += KeyText(e.hash) + " " + e.name + "\n";
    if (!WriteFileAtomic(made / kManifest, text, error)) return false;
    fs::create_directories(pack, ec);
    if (Stopped(work, error)) return false;
    if (off && !config.Apply({{"custom_textures", "true"}}, error)) return false;
    // All of them at once, so the game never sees half. An older set steps aside first and goes last; EndSwap ends this
    // when it is cut off
    bool moved = !there || MoveFileExW(Folder().c_str(), OldFolder().c_str(), 0);
    if (!moved || !MoveFileExW(made.c_str(), Folder().c_str(), 0)) {
        error = "Could not move the textures into place: " + LastErrorText(GetLastError());
        std::string ignored;
        if (there && moved) MoveFileExW(OldFolder().c_str(), Folder().c_str(), 0);
        if (off) config.Apply({{"custom_textures", "false"}}, ignored);
        return false;
    }
    if (there) EndSwap();
    return true;
}

bool HdTextures::Install(Work& work, std::string& error) {
    Com com;
    Upscaler given = upscaler_;
    bool ok = false;
    try {
        ok = Make(work, error);
    } catch (const std::exception& e) {
        error = e.what();
    }
    upscaler_ = given;  // the downloaded tool goes with the work folder
    std::error_code ec;
    fs::remove_all(WorkFolder(), ec);
    fs::remove(exe_dir_ / "textures", ec);  // only when it is empty
    return ok;
}

bool HdTextures::Remove(Work& work, std::string& error) {
    Manifest m;
    const bool there = ReadManifest(Folder(), m);
    if (!RemoveFiles(Folder(), work, error)) return false;
    if (there && m.turned_on) TomlFile(exe_dir_ / "settings.toml").Apply({{"custom_textures", "false"}}, error);
    picked_ = false;
    return true;
}

bool HdTextures::RemoveFiles(const fs::path& folder, Work& work, std::string& error) {
    Manifest m;
    if (!ReadManifest(folder, m)) {
        error = "The list of installed textures is missing, so nothing was removed.";
        return false;
    }
    work.Step("Removing the HD textures");
    std::error_code ec;
    size_t done = 0, stuck = 0;
    for (const Entry& e : m.files) {
        // one that was changed since is the player's own now
        std::string data;
        fs::path file = folder / e.name;
        if (ReadFile(file, data) && Hash(data.data(), data.size()) == e.hash && !fs::remove(file, ec)) stuck++;
        work.Report(++done, m.files.size());
    }
    if (stuck) {
        error = std::to_string(stuck) + " files are in use. Close the game and try again.";
        return false;
    }
    if (!fs::remove(folder / kManifest, ec)) {
        error = "The list of installed textures could not be removed: " + LastErrorText(uint32_t(ec.value()));
        return false;
    }
    fs::remove(folder, ec);  // stays when the player put something in it
    return true;
}

}  // namespace ae::hd
