#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// The one antialiasing choice, the graphics presets and what suits a PC. Pure, and compiled into the launcher too, so
// both show and pick the same. docs/renderer_choice.md has the measurements behind the numbers
namespace app::presets {

// the settings msaa, msaa_alpha, msaa_shading, ssaa and post_aa (by app::PostAA)
struct Aa {
    uint32_t msaa = 0;
    bool alpha = false, shading = false;
    uint32_t ssaa = 100, post = 0;
};
struct AaChoice {
    const char* name;
    const char* help;  // one plain sentence, in the menu font's characters
    Aa aa;
};
const std::vector<AaChoice>& AaChoices();  // from light to heavy
int AaIndex(const Aa& aa);  // -1: a mix that is not in the list. alpha hardly shows and makes no other choice

enum class Preset : uint32_t { Automatic, Low, Medium, High, Ultra, Max, Custom };
inline constexpr int kPresets = 7;
const char* Key(Preset p);   // in the settings file: "automatic"
const char* Name(Preset p);  // "Automatic"
const char* Help(Preset p);
bool FromKey(const std::string& key, Preset& p);

struct Graphics {
    Aa aa;
    uint32_t aniso = 0, render_percent = 100;
    uint32_t fps_cap = 1;  // 1: the monitor's refresh rate
    bool hd_textures = true, hd_movies = true;
};
// what is installed; a preset neither sets nor looks at the switch of a missing one
struct Extras {
    bool textures = false, movies = false;
};
Extras Installed(const std::filesystem::path& exe_dir);

Graphics Values(Preset p);  // Low to Max
bool Same(const Graphics& a, const Graphics& b, const Extras& have);
Preset Find(const Graphics& g, const Extras& have);  // Low to Max, or Custom
// what a settings file with this graphics_preset (empty: none) and these settings has. One from before the presets, or
// changed by hand, keeps its settings: it is the preset they make, or Custom
Preset OfFile(const std::string& key, const Graphics& g, const Extras& have);

struct Pc {
    std::string card;  // as Windows names it
    bool integrated = false;
    uint64_t memory = 0;  // the card's own, in bytes
    int level = 0;        // its Direct3D 11 feature level: 121 is 12_1; asked only of a card that is not in the table
    uint32_t threads = 0;
    uint32_t width = 0, height = 0, hz = 0;  // what the game shows
    uint32_t rays = 0;  // the four ray tracing settings added up, Low 1 and High 2. No preset turns them on
};
bool KnownCard(const std::string& name);

struct Weighed;
struct Rule {
    const char* id;
    bool (*applies)(const Weighed& w);
    Preset pick;
    const char* why;  // one plain sentence for the player
};
// everything the rules look at
struct Weighed {
    bool known = false, integrated = false;
    double speed = 0;   // RTX 3080: 100
    double memory = 0;  // GB
    double pixels = 0;  // millions
    uint32_t fps = 0;   // aimed at: the refresh rate, or less when card or processor are too slow for it
    bool lowered = false;
    bool rays = false;
    double score = 0;   // 1: as much speed for the pixels a second as the RTX 3080 has at 2560x1440 and 240
};
Weighed Weigh(const Pc& pc);
const std::vector<Rule>& Rules();  // the first match wins, the last one always matches

struct Pick {
    const Rule* rule;
    Preset preset;
    Graphics graphics;
    uint32_t fps;
};
Pick Recommend(const Pc& pc);

// Ultra at the refresh rate: the rate this PC holds with it, ray tracing included. The refresh rate, its half, its
// third and so on, but not under 60. What a preset's frame rate cap stands for, so no setting changes with it
uint32_t SteadyFps(const Pc& pc);

}  // namespace app::presets
