#include "app/presets.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>
#include <string_view>

namespace app::presets {

const std::vector<AaChoice>& AaChoices() {
    static const std::vector<AaChoice> list = {
        {"Off", "Jagged edges stay. The fastest", {}},
        {"FXAA", "Smooths the finished picture, a little soft. Almost free", {0, false, false, 100, 1}},
        {"SMAA", "Smooths the finished picture, stays sharp. Costs little", {0, false, false, 100, 2}},
        {"MSAA 2x", "Smooths the edges of objects a little. Costs little", {2, true, false, 100, 0}},
        {"MSAA 4x", "Smooths the edges of objects well. Costs some speed", {4, true, false, 100, 0}},
        {"MSAA 8x", "Smooths the edges of objects very well. Costs more", {8, true, false, 100, 0}},
        {"MSAA 4x and SMAA", "Smooth objects and a smooth picture. Costs some speed", {4, true, false, 100, 2}},
        {"MSAA 8x and SMAA", "The smoothest edges that are still fast on a strong card", {8, true, false, 100, 2}},
        {"SGSSAA 4x", "Smooths whole surfaces too, for a calm picture. Slow", {4, true, true, 100, 0}},
        {"SSAA 1.5x", "Draws the game larger, then shrinks it. Sharp and slow", {0, false, false, 150, 0}},
        {"SGSSAA 8x", "The calmest surfaces and edges. Very slow", {8, true, true, 100, 0}},
        {"SSAA 2x", "Draws four times the pixels. The sharpest, the slowest", {0, false, false, 200, 0}},
    };
    return list;
}

int AaIndex(const Aa& aa) {
    const std::vector<AaChoice>& list = AaChoices();
    for (size_t i = 0; i < list.size(); i++) {
        const Aa& c = list[i].aa;
        if (c.msaa == aa.msaa && c.ssaa == aa.ssaa && c.post == aa.post && (!c.msaa || c.shading == aa.shading)) return int(i);
    }
    return -1;
}

namespace {

constexpr struct {
    const char *key, *name, *help;
} kNames[kPresets] = {
    {"automatic", "Automatic", "Picks what suits this PC and its monitor"},
    {"low", "Low", "For weak graphics cards. 60 frames a second"},
    {"medium", "Medium", "Smooth edges at little cost"},
    {"high", "High", "Smoother edges and sharp textures, for a good card"},
    {"ultra", "Ultra", "The best picture that still runs at high frame rates"},
    {"max", "Max", "The best picture. May not hold high frame rates"},
    {"custom", "Custom", "Your own mix of the settings below"},
};

}  // namespace

const char* Key(Preset p) { return kNames[size_t(p)].key; }
const char* Name(Preset p) { return kNames[size_t(p)].name; }
const char* Help(Preset p) { return kNames[size_t(p)].help; }
bool FromKey(const std::string& key, Preset& p) {
    for (int i = 0; i < kPresets; i++)
        if (key == kNames[i].key) {
            p = Preset(i);
            return true;
        }
    return false;
}

Extras Installed(const std::filesystem::path& exe_dir) {
    std::error_code ec;
    Extras have;
    have.textures = std::filesystem::exists(exe_dir / "textures" / "replacement" / "~hd", ec);
    for (const char* dir : {"hd_moves", "hd_films"})
        for (std::filesystem::directory_iterator it(exe_dir / "movies" / dir, ec), end; !ec && !have.movies && it != end; it.increment(ec))
            have.movies = it->path().extension() == ".mp4";
    return have;
}

Graphics Values(Preset p) {
    auto aa = [](const char* name) {
        for (const AaChoice& c : AaChoices())
            if (std::string_view(c.name) == name) return c.aa;
        return Aa{};
    };
    switch (p) {
        case Preset::Low: return {{}, 4, 75, 60, false, false};
        case Preset::Medium: return {aa("SMAA"), 8};
        case Preset::High: return {aa("MSAA 4x and SMAA"), 16};
        case Preset::Max: return {aa("SSAA 2x"), 16};
        default: return {aa("MSAA 8x and SMAA"), 16};
    }
}

bool Same(const Graphics& a, const Graphics& b, const Extras& have) {
    const Aa &x = a.aa, &y = b.aa;
    return x.msaa == y.msaa && x.ssaa == y.ssaa && x.post == y.post && (!x.msaa || x.shading == y.shading) &&
           a.aniso == b.aniso && a.render_percent == b.render_percent && a.fps_cap == b.fps_cap &&
           (!have.textures || a.hd_textures == b.hd_textures) && (!have.movies || a.hd_movies == b.hd_movies);
}

Preset Find(const Graphics& g, const Extras& have) {
    for (Preset p : {Preset::Low, Preset::Medium, Preset::High, Preset::Ultra, Preset::Max})
        if (Same(g, Values(p), have)) return p;
    return Preset::Custom;
}

Preset OfFile(const std::string& key, const Graphics& g, const Extras& have) {
    Preset p = Preset::Custom;
    const bool known = FromKey(key, p);
    return known && (p == Preset::Automatic || p == Preset::Custom) ? p : Find(g, have);
}

namespace {

// Speed next to an RTX 3080 (100), by the usual distance between the cards in benchmarks and rounded down. Only the
// RTX 3080 and the UHD 770 were measured with this game. The first that fits wins, so the longer name comes first
constexpr struct {
    const char* name;
    double speed;
    bool integrated = false;
} kCards[] = {
    {"RTX 5090", 260}, {"RTX 5080", 180}, {"RTX 5070 TI", 155}, {"RTX 5070", 125}, {"RTX 5060 TI", 88}, {"RTX 5060", 75}, {"RTX 5050", 50},
    {"RTX 4090", 200}, {"RTX 4080", 155}, {"RTX 4070 TI", 125}, {"RTX 4070 SUPER", 115}, {"RTX 4070", 98}, {"RTX 4060 TI", 74}, {"RTX 4060", 58},
    {"RTX 4050", 45}, {"RTX 3090", 110}, {"RTX 3080 TI", 108}, {"RTX 3080", 100}, {"RTX 3070 TI", 82}, {"RTX 3070", 75}, {"RTX 3060 TI", 65},
    {"RTX 3060", 48}, {"RTX 3050", 32}, {"RTX 2080 TI", 80}, {"RTX 2080", 60}, {"RTX 2070", 50}, {"RTX 2060", 42},
    {"GTX 1660", 30}, {"GTX 1650", 19}, {"GTX 1630", 11}, {"GTX 1080 TI", 53}, {"GTX 1080", 40}, {"GTX 1070", 32}, {"GTX 1060", 21},
    {"GTX 1050 TI", 12}, {"GTX 1050", 10}, {"GT 1030", 5}, {"GTX 980 TI", 30}, {"GTX 980", 23}, {"GTX 970", 19}, {"GTX 960", 12}, {"GTX 950", 10},
    {"RX 9070 XT", 160}, {"RX 9070", 140}, {"RX 9060", 80}, {"RX 7900 XTX", 165}, {"RX 7900 XT", 145}, {"RX 7900", 118}, {"RX 7800", 105},
    {"RX 7700", 90}, {"RX 7600", 58}, {"RX 6950", 115}, {"RX 6900", 105}, {"RX 6800 XT", 98}, {"RX 6800", 84}, {"RX 6750", 72}, {"RX 6700", 58},
    {"RX 6650", 54}, {"RX 6600 XT", 50}, {"RX 6600", 42}, {"RX 6500", 24}, {"RX 6400", 18}, {"RX 5700", 44}, {"RX 5600", 38}, {"RX 5500", 24},
    {"RADEON VII", 45}, {"RX VEGA 64", 38}, {"RX VEGA 56", 34}, {"RX 590", 25}, {"RX 580", 23}, {"RX 570", 20}, {"RX 560", 9}, {"RX 550", 5},
    {"RX 480", 22}, {"RX 470", 19}, {"RX 460", 8},
    {"ARC B580", 70}, {"ARC B570", 60}, {"ARC A770", 60}, {"ARC A750", 55}, {"ARC A580", 48}, {"ARC A380", 17},
    {"VANGOGH", 9, true}, {"CUSTOM GPU 0405", 9, true}, {"CUSTOM GPU 0932", 9, true},  // Steam Deck
    {"RADEON 890M", 17, true}, {"RADEON 880M", 15, true}, {"RADEON 780M", 13, true}, {"RADEON 760M", 10, true}, {"RADEON 680M", 11, true},
    {"RADEON 660M", 7, true}, {"RADEON GRAPHICS", 4, true}, {"RADEON VEGA", 4, true}, {"RADEON RX VEGA", 4, true},
    {"ARC 140V", 17, true}, {"ARC GRAPHICS", 14, true}, {"IRIS XE", 6, true}, {"UHD GRAPHICS 770", 3.4, true}, {"UHD GRAPHICS", 1.5, true},
    {"HD GRAPHICS", 1, true}, {"IRIS", 2.5, true},
};

// "AMD Radeon(TM) RX 6800M" to "AMD RADEON RX 6800M"
std::string Plain(std::string_view name) {
    std::string s;
    for (size_t i = 0; i < name.size(); i++) {
        if (name[i] == '(') {
            size_t end = name.find(')', i);
            if (end == std::string_view::npos) break;
            i = end;
            s += ' ';
        } else {
            s += char(std::toupper(static_cast<unsigned char>(name[i])));
        }
    }
    s.erase(std::unique(s.begin(), s.end(), [](char a, char b) { return a == ' ' && b == ' '; }), s.end());
    return s;
}

struct Card {
    double speed = 0;
    bool integrated = false;
};
bool Lookup(const std::string& name, Card& card) {
    const std::string s = Plain(name);
    for (const auto& c : kCards) {
        const std::string_view want = c.name;
        size_t at = s.find(want);
        if (at == std::string::npos) continue;
        std::string_view rest = std::string_view(s).substr(at + want.size());
        const bool digits = std::isdigit(static_cast<unsigned char>(want.back())) != 0;
        bool mobile = s.find("LAPTOP") != std::string::npos || s.find("MAX-Q") != std::string::npos;
        if (digits && !c.integrated && !rest.empty() && (rest[0] == 'M' || rest[0] == 'S')) {  // RX 6800M, RX 6800S
            mobile = true;
            rest.remove_prefix(1);
        }
        if (!rest.empty() && std::isalnum(static_cast<unsigned char>(rest[0]))) continue;
        card = {c.speed * (mobile ? 0.7 : 1.0), c.integrated};
        return true;
    }
    return false;
}

constexpr double kMeasured = 2560.0 * 1440 * 240 / 1e6;  // million pixels a second: where the RTX 3080 holds Ultra
constexpr double kPlain = 0.65;  // the score that draws the plain picture; the UHD 770's 45 million pixels a second fit it

// The share of the speed that ray tracing leaves. Measured with all four on High, where the RTX 3080 holds Ultra at 120
// frames a second at 2560x1440 and 60 at 3840x2160, which has fewer rays for its pixels (raytracing.cpp). Less is estimated
double AfterRays(uint32_t rays, uint32_t height) {
    if (!rays) return 1;
    return 1 / (1 + (height >= 2000 ? 0.75 : 1) * (0.25 + 0.75 * std::min(rays, 8u) / 8));
}

// the refresh rate, or less for a processor that is too slow for it
uint32_t MostFps(const Pc& pc) {
    const uint32_t hz = pc.hz > 1 ? pc.hz : 60;
    if (pc.threads && pc.threads <= 4) return std::min(hz, 60u);
    if (pc.threads && pc.threads <= 8) return std::min(hz, 120u);
    return hz;
}

double Memory(double pixels) { return std::max(3.0, pixels * 0.9); }  // GB for 8 samples or 4 times the pixels

}  // namespace

bool KnownCard(const std::string& name) {
    Card c;
    return Lookup(name, c);
}

Weighed Weigh(const Pc& pc) {
    Weighed w;
    Card card;
    w.known = Lookup(pc.card, card);
    w.integrated = w.known ? card.integrated : pc.integrated;
    w.memory = double(pc.memory) / double(1ull << 30);
    w.speed = card.speed;
    if (!w.known) {  // careful: a guess from its memory, far below what a new card does
        if (w.integrated) w.speed = 2.5;
        else if (pc.level >= 121) w.speed = std::min(30.0, w.memory * 3);
        else w.speed = std::min(6.0, w.memory * 1.5);
        w.speed = std::max(w.speed, 1.0);
    }
    w.rays = pc.rays != 0;
    w.speed *= AfterRays(pc.rays, pc.height);
    w.pixels = double(pc.width ? pc.width : 1920) * double(pc.height ? pc.height : 1080) / 1e6;
    const uint32_t hz = pc.hz > 1 ? pc.hz : 60;
    auto score = [&](uint32_t fps) { return w.speed / 100 / (w.pixels * fps / kMeasured); };
    w.fps = MostFps(pc);
    // with ray tracing a lower rate that holds comes before a high one that doesn't
    const double least = w.rays ? 0.999 : kPlain;
    for (uint32_t less : {120u, 60u})
        if (score(w.fps) < least && w.fps > less) w.fps = less;
    w.lowered = w.fps != hz;
    w.score = score(w.fps);
    return w;
}

const std::vector<Rule>& Rules() {
    static const std::vector<Rule> rules = {
        {"slow", [](const Weighed& w) { return w.score < kPlain; }, Preset::Low,
         "Your graphics card is slow for this resolution, so speed comes before looks."},
        {"integrated", [](const Weighed& w) { return w.integrated; }, Preset::Medium,
         "Graphics built into the processor share the PC's memory, which makes the heavier kinds of antialiasing slow."},
        {"little-memory", [](const Weighed& w) { return w.memory < 2.9; }, Preset::Medium,
         "Your graphics card has too little memory of its own for the heavier settings."},
        {"unknown", [](const Weighed& w) { return !w.known; }, Preset::Medium,
         "Your graphics card is not in our table yet, so this is a careful choice. Try High if it runs well."},
        {"plenty", [](const Weighed& w) { return w.score >= 2.5 && w.memory >= Memory(w.pixels); }, Preset::Max,
         "Your graphics card is far faster than this monitor needs, so the best picture fits too."},
        {"strong", [](const Weighed& w) { return w.score >= 0.999 && w.memory >= Memory(w.pixels); }, Preset::Ultra,
         "Your graphics card is fast enough for smooth edges at this resolution and frame rate."},
        {"good", [](const Weighed& w) { return w.score >= 0.8; }, Preset::High,
         "Your graphics card holds this frame rate, with a little less antialiasing than the strongest."},
        {"fits", [](const Weighed&) { return true; }, Preset::Medium,
         "Your graphics card is just fast enough for this resolution and frame rate, so the settings stay light."},
    };
    return rules;
}

Pick Recommend(const Pc& pc) {
    const Weighed w = Weigh(pc);
    const Rule& rule = *std::find_if(Rules().begin(), Rules().end(), [&](const Rule& r) { return r.applies(w); });
    Pick pick{&rule, rule.pick, Values(rule.pick), w.fps};
    pick.graphics.fps_cap = w.lowered ? w.fps : 1;
    if (rule.pick == Preset::Low) {  // as many pixels as it can draw in time
        int fives = int(std::sqrt(w.score / kPlain) * 20 + 0.01);
        pick.graphics.render_percent = uint32_t(std::clamp(fives * 5, 50, 100));
    }
    if (w.memory < 2.9) pick.graphics.hd_textures = false;
    return pick;
}

uint32_t SteadyFps(const Pc& pc) {
    const Weighed w = Weigh(pc);
    const uint32_t hz = pc.hz > 1 ? pc.hz : 60, most = MostFps(pc);
    uint32_t fps = hz;
    // each frame then stays on the monitor for the same number of refreshes
    for (uint32_t n = 2; (fps > most || w.score * w.fps / fps < 0.999) && hz / n >= 59; n++) fps = hz / n;
    return fps;
}

}  // namespace app::presets
