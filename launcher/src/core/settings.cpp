#include "core/settings.h"

#include <algorithm>
#include <regex>

#include "core/toml_edit.h"

namespace ae {

void TomlFile::Load() {
    std::error_code ec;
    time_ = fs::last_write_time(path_, ec);
    exists_ = !ec;
    text_.clear();
    table_.clear();
    broken_.clear();
    if (!exists_) return;
    if (!ReadFile(path_, text_)) {
        broken_ = "it cannot be opened";
        return;
    }
    toml::table t;
    if (toml_edit::Parse(text_, t, broken_)) table_ = std::move(t);
}

bool TomlFile::ReloadIfChanged() {
    std::error_code ec;
    auto now = fs::last_write_time(path_, ec);
    if (exists_ == !ec && (ec || now == time_)) return false;
    Load();
    return true;
}

bool TomlFile::Apply(const std::vector<Change>& changes, std::string& error) {
    Load();
    if (!broken_.empty()) {
        error = Utf8(path_.filename()) + " cannot be read, " + broken_;
        return false;
    }
    std::string text = text_;
    for (auto& [key, literal] : changes) {
        bool ok = literal.empty() ? toml_edit::Remove(text, key) : toml_edit::Set(text, key, literal);
        if (!ok) {
            error = "Could not change " + key + " in " + Utf8(path_.filename()) + ". Nothing was written.";
            return false;
        }
    }
    if (text == text_) return true;
    if (!WriteFileAtomic(path_, text, error)) return false;
    Load();
    return true;
}

bool TomlFile::SetAside(std::string& error) {
    std::error_code ec;
    fs::path to = path_;
    to += L".bak";
    for (int i = 2; fs::exists(to, ec); i++) {
        to = path_;
        to += L".bak" + std::to_wstring(i);
    }
    fs::rename(path_, to, ec);
    if (ec) error = "Could not rename " + Utf8(path_.filename()) + ": " + LastErrorText(uint32_t(ec.value()));
    Load();
    return !ec;
}

namespace settings {

const std::vector<Row>& Rows() {
    static const std::vector<Row> rows = {
        {Page::Display, Kind::Monitor, "monitor", "Monitor", "The screen the game opens on.", "\"\"", {}},
        {Page::Display, Kind::Choice, "display_mode", "Display mode", "", "\"borderless\"",
         {{"Borderless", "\"borderless\""}, {"Fullscreen", "\"fullscreen\""}, {"Windowed", "\"windowed\""}}},
        {Page::Display, Kind::Resolution, "width", "Resolution",
         "A shape of 3:2 or wider shows the game in 16:9 or wider, any other in 4:3.", "0", {}},
        {Page::Display, Kind::Percent, "render_percent", "Render resolution",
         "Draws the game larger or smaller than the resolution above. More is sharper and slower.", "100", {}},
        {Page::Display, Kind::Choice, "upscaling", "Upscaling",
         "FSR 1 sharpens a render resolution below 100%. FSR 3 needs Direct3D 12, smooths edges and sets the render resolution itself.", "\"fsr1\"",
         {{"AMD FSR 1", "\"fsr1\""}, {"AMD FSR 3 Quality", "\"fsr3_quality\""}, {"AMD FSR 3 Balanced", "\"fsr3_balanced\""},
          {"AMD FSR 3 Performance", "\"fsr3_performance\""}, {"AMD FSR 3 Native, slower than off", "\"fsr3_native\""}, {"Off", "\"off\""}}},
        {Page::Display, Kind::Toggle, "frame_generation", "Frame generation",
         "Shows a made up frame between two drawn ones, by AMD FSR 3. Best from 60 drawn frames up; needs Direct3D 12.", "false", {}},
        {Page::Display, Kind::Toggle, "vsync", "Vertical sync", "Stops the picture from tearing.", "true", {}},
        {Page::Display, Kind::Choice, "fps_cap", "Maximum frame rate",
         "The game was made for 60. More is smoother and needs a faster PC.", "60",
         {{"30", "30"}, {"60", "60"}, {"75", "75"}, {"90", "90"}, {"120", "120"}, {"144", "144"}, {"165", "165"},
          {"240", "240"}, {"360", "360"}, {"Monitor's refresh rate", "1"}, {"Unlimited", "0"}}},
        {Page::Display, Kind::Choice, "ultrawide", "Ultrawide view",
         "On a screen wider than 16:9, such as 21:9, shows more of the level at the sides.", "1", {{"On", "1"}, {"Off", "0"}}},
        {Page::Display, Kind::Toggle, "hdr_output", "HDR output", "Used only on a screen with Windows HDR turned on.", "true", {}},
        {Page::Display, Kind::Choice, "colour_blind", "Colour blind mode", "", "0",
         {{"Off", "0"}, {"Protanopia", "1"}, {"Deuteranopia", "2"}, {"Tritanopia", "3"}}},

        {Page::Graphics, Kind::Preset, "graphics_preset", "Graphics preset", "", "\"automatic\"", {}},
        {Page::Graphics, Kind::Renderer, "renderer", "Renderer",
         "What draws the picture. The list has the installed ones.", "", {}},
        {Page::Graphics, Kind::Aa, "msaa", "Anti-aliasing", "", "0", {}},
        {Page::Graphics, Kind::Choice, "ray_tracing", "Ray tracing",
         "Soft shade where objects meet. Needs Direct3D 12 and a graphics card with DXR 1.1.", "\"off\"",
         {{"Off", "\"off\""}, {"Low", "\"low\""}, {"High", "\"high\""}}},
        {Page::Graphics, Kind::Choice, "ray_traced_shadows", "Ray traced shadows",
         "Shadows of characters by ray tracing, sharp where they touch the ground. Needs the same.", "\"off\"",
         {{"Off", "\"off\""}, {"Low", "\"low\""}, {"High", "\"high\""}}},
        {Page::Graphics, Kind::Choice, "ray_traced_bounce_light", "Ray traced bounce light",
         "Surfaces light each other. Path traced follows the light over several, for the fastest cards. Needs the same.", "\"off\"",
         {{"Off", "\"off\""}, {"Low", "\"low\""}, {"High", "\"high\""}, {"Path traced", "\"path\""}}},
        {Page::Graphics, Kind::Choice, "ray_traced_effect_light", "Ray traced effect light",
         "Beams, shots and sparks light what is around them. Needs the same.", "\"off\"",
         {{"Off", "\"off\""}, {"Low", "\"low\""}, {"High", "\"high\""}}},
        {Page::Graphics, Kind::Choice, "anisotropic_filtering", "Anisotropic filtering",
         "Keeps textures sharp when seen at an angle.", "0",
         {{"Off", "0"}, {"2x", "2"}, {"4x", "4"}, {"8x", "8"}, {"16x", "16"}}},
        {Page::Graphics, Kind::Toggle, "async_shaders", "Prepare shaders in the background",
         "Avoids stutter; an object can appear a moment late the first time it is seen.", "true", {}},

        {Page::Sound, Kind::Choice, "audio_output", "Speakers", "Automatic follows the speakers set up in Windows.", "0",
         {{"Automatic", "0"}, {"Mono", "3"}, {"Stereo", "1"}, {"5.1 surround", "2"}}},

        {Page::System, Kind::Toggle, "pause_on_focus_loss", "Pause in the background",
         "Stops the game and its sound while another window is in front.", "true", {}},

        {Page::System, Kind::Toggle, "mods", "Use mods",
         "Folders in mods beside the game replace its files. Read when the game starts.", "true", {}},

        {Page::Textures, Kind::Toggle, "custom_textures", "Use replacement textures",
         "Draws the .png and .dds images in textures\\replacement in place of the game's own.", "true", {}},
        {Page::Textures, Kind::Toggle, "dump_textures", "Save the game's textures",
         "Writes each texture the game shows into textures\\dumps, to edit or enlarge. Slows the game down.", "false", {}},
        {Page::Textures, Kind::Choice, "texture_dump_format", "Format for saved textures",
         "DDS keeps the original compression and smaller sizes.", "0", {{"PNG", "0"}, {"DDS", "1"}}},

        {Page::Controls, Kind::Choice, "modern_controls", "Control scheme",
         "Modern, in every form: RT attacks, LT blocks, LB and RB morph. In the gun form the D-pad changes guns.", "1",
         {{"Modern", "1"}, {"Original", "0"}}},
        {Page::Controls, Kind::Choice, "modern_camera", "Camera",
         "Modern turns freely in every direction and comes back behind you as you run on. The D-pad does it at once.", "1",
         {{"Modern", "1"}, {"Original", "0"}}},
        {Page::Controls, Kind::Choice, "camera_distance", "Camera distance", "For the Modern camera.", "1",
         {{"Near", "0"}, {"Normal", "1"}, {"Far", "2"}}},
        {Page::Controls, Kind::Choice, "time_dilation_speed", "Time Dilation speed",
         "100% is the original speed. Lower gives you more time for each press.", "85",
         {{"100% (original)", "100"}, {"95%", "95"}, {"90%", "90"}, {"85%", "85"}, {"80%", "80"}, {"75%", "75"}, {"70%", "70"},
          {"65%", "65"}, {"60%", "60"}, {"55%", "55"}, {"50%", "50"}}},
    };
    return rows;
}


bool Flag(const toml::table& t, const Row& row) { return t[row.key].value_or(std::string_view(row.fallback) == "true"); }

// read as the game reads it, into a uint32_t with its default for anything else
int64_t Number(const toml::table& t, const Row& row) { return t[row.key].value_or(uint32_t(std::strtoul(row.fallback, nullptr, 10))); }

std::string Text(const toml::table& t, std::string_view key) { return t[key].value_or(std::string()); }

int OptionIndex(const toml::table& t, const Row& row) {
    bool text = row.fallback[0] == '"';
    std::string now = text ? toml_edit::Quote(t[row.key].value_or(std::string())) : std::to_string(Number(t, row));
    std::string_view key = row.key;
    // the game's own limits
    if (key == "colour_blind" || key == "audio_output") now = std::to_string(std::min<int64_t>(Number(t, row), 3));
    if (key == "modern_controls" || key == "modern_camera" || key == "ultrawide") now = std::to_string(std::min<int64_t>(Number(t, row), 1));
    if (key == "camera_distance") now = std::to_string(std::min<int64_t>(Number(t, row), 2));
    if (key == "texture_dump_format") now = std::to_string(std::min<int64_t>(Number(t, row), 1));
    int fallback = -1;
    for (size_t i = 0; i < row.options.size(); i++) {
        if (now == row.options[i].literal) return int(i);
        if (std::string_view(row.fallback) == row.options[i].literal) fallback = int(i);
    }
    return text ? fallback : -1;  // the game takes an unknown word as its default
}

std::string RendererName(const toml::table& t) {
    std::string name = Text(t, "renderer");
    if (name == "d3d11" || name == "d3d12" || name == "vulkan") return name;
    if (auto old = t["direct3d"].value<int64_t>()) return *old == 11 ? "d3d11" : "d3d12";
    return {};
}

namespace {

constexpr const char* kPost[] = {"off", "fxaa", "smaa"};
const char* Bool(bool on) { return on ? "true" : "false"; }

}  // namespace

// with the game's own limits and defaults
app::presets::Graphics GraphicsOf(const toml::table& t) {
    app::presets::Graphics g;
    g.aa.msaa = std::min(t["msaa"].value_or(0u), 8u);
    g.aa.alpha = t["msaa_alpha"].value_or(false);
    g.aa.shading = t["msaa_shading"].value_or(false);
    g.aa.ssaa = std::clamp(t["ssaa"].value_or(100u), 100u, 200u);
    const std::string post = Text(t, "post_aa");
    for (uint32_t i = 0; i < 3; i++)
        if (post == kPost[i]) g.aa.post = i;
    g.aniso = t["anisotropic_filtering"].value_or(0u);
    g.render_percent = t["render_percent"].value_or(100u);
    g.fps_cap = t["fps_cap"].value_or(60u);
    g.hd_textures = t["custom_textures"].value_or(true);
    g.hd_movies = t["hd_movies"].value_or(true);
    return g;
}

uint32_t RaysOf(const toml::table& t) {
    const std::string renderer = RendererName(t);
    if (!renderer.empty() && renderer != "d3d12") return 0;
    uint32_t rays = 0;
    for (const char* key : {"ray_tracing", "ray_traced_shadows", "ray_traced_bounce_light", "ray_traced_effect_light"}) {
        const std::string value = Text(t, key);
        rays += value == "path" ? 3 : value == "high" ? 2 : value == "low" ? 1 : 0;
    }
    return rays;
}

app::presets::Preset PresetOf(const TomlFile& file, const app::presets::Extras& have) {
    if (!file.Exists()) return app::presets::Preset::Automatic;
    return app::presets::OfFile(Text(file.Table(), "graphics_preset"), GraphicsOf(file.Table()), have);
}

std::vector<TomlFile::Change> AaChanges(const app::presets::Aa& aa) {
    return {{"msaa", std::to_string(aa.msaa)}, {"msaa_alpha", Bool(aa.alpha)}, {"msaa_shading", Bool(aa.shading)},
            {"ssaa", std::to_string(aa.ssaa)}, {"post_aa", toml_edit::Quote(kPost[std::min(aa.post, 2u)])}};
}

std::vector<TomlFile::Change> PresetChanges(app::presets::Preset p, const app::presets::Graphics& g, const app::presets::Extras& have) {
    std::vector<TomlFile::Change> changes = AaChanges(g.aa);
    changes.push_back({"graphics_preset", toml_edit::Quote(app::presets::Key(p))});
    changes.push_back({"anisotropic_filtering", std::to_string(g.aniso)});
    changes.push_back({"render_percent", std::to_string(g.render_percent)});
    changes.push_back({"fps_cap", std::to_string(g.fps_cap)});
    if (have.textures) changes.push_back({"custom_textures", Bool(g.hd_textures)});
    if (have.movies) changes.push_back({"hd_movies", Bool(g.hd_movies)});
    return changes;
}

std::vector<TomlFile::Change> WithPreset(const TomlFile& file, const app::presets::Extras& have, const app::presets::Graphics* automatic,
                                         std::vector<TomlFile::Change> changes) {
    using app::presets::Preset;
    auto has = [&](std::string_view key) {
        return std::any_of(changes.begin(), changes.end(), [&](const TomlFile::Change& c) { return c.first == key; });
    };
    if (has("graphics_preset")) return changes;
    bool own = has("custom_textures") && have.textures;
    for (const char* key : {"msaa", "ssaa", "post_aa", "anisotropic_filtering", "render_percent", "fps_cap"}) own |= has(key);
    if (!own) {
        if (!file.Exists()) changes.push_back({"graphics_preset", "\"automatic\""});
        return changes;
    }
    const Preset now = PresetOf(file, have);
    if (now == Preset::Automatic) {
        std::vector<TomlFile::Change> all = PresetChanges(Preset::Custom, automatic ? *automatic : GraphicsOf(file.Table()), have);
        all.insert(all.end(), changes.begin(), changes.end());
        return all;
    }
    if (file.Table().contains("graphics_preset")) changes.push_back({"graphics_preset", "\"custom\""});
    return changes;
}

std::vector<TomlFile::Change> Defaults(const toml::table& t, Page page) {
    std::vector<TomlFile::Change> changes;
    auto reset = [&](const char* key, const char* literal) {
        if (t.contains(key)) changes.push_back({key, literal});
    };
    // render resolution and frame rate belong to a preset while there is one
    const bool preset = t.contains("graphics_preset") && Text(t, "graphics_preset") != "custom";
    for (const Row& row : Rows()) {
        if (row.page != page || row.kind == Kind::Preset) continue;
        const std::string_view key = row.key;
        if (preset && (key == "render_percent" || key == "fps_cap")) continue;
        reset(row.key, row.fallback);
        if (row.kind == Kind::Aa)
            for (auto& [k, literal] : AaChanges({}))
                if (k != row.key) reset(k.c_str(), literal.c_str());
        if (row.kind == Kind::Resolution) reset("height", row.fallback);
        if (row.kind == Kind::Renderer) reset("direct3d", "");
    }
    return changes;
}

}  // namespace settings

const char kNewConfig[] =
    "# The launcher's own options. The game's settings are in settings.toml.\n"
    "\n"
    "# GitHub repository the updates come from, as owner/name. Empty: updates are off and nothing is ever asked online.\n"
    "update_repo = \"" LAUNCHER_UPDATE_REPO "\"\n"
    "# When the launcher starts: auto looks for a new release and installs it, ask only says there is one, off does nothing\n"
    "update_mode = \"auto\"\n"
    "# The release file to install. The release must also carry <this name>.sha256 with its SHA-256.\n"
    "update_asset = \"AlterEcho.zip\"\n"
    "\n"
    "# What the launcher does when the game starts: minimize, stay or close\n"
    "after_launch = \"minimize\"\n"
    "# The game's menu sounds in the launcher\n"
    "menu_sounds = true\n"
    "\n"
    "# How the game is started\n"
    "launch_skip_movies = false\n"
    "launch_widescreen = false\n"
    "launch_level = \"\"\n"
    "launch_mute = false\n"
    "# More of the game's own options, after --game\n"
    "launch_game_args = \"\"\n"
    "# Arguments for AlterEcho.exe itself, before --game\n"
    "launch_exe_args = \"\"\n";

LauncherConfig ReadConfig(const toml::table& t) {
    LauncherConfig c;
    c.update_repo = t["update_repo"].value_or(std::string());
    c.update_api = t["update_api"].value_or(std::string("https://api.github.com"));
    c.update_asset = t["update_asset"].value_or(std::string("AlterEcho.zip"));
    c.update_mode = t["update_mode"].value_or(std::string("auto"));
    c.update_done = t["update_done"].value_or(std::string());
    c.sounds = t["menu_sounds"].value_or(true);
    c.skip_movies = t["launch_skip_movies"].value_or(false);
    c.widescreen = t["launch_widescreen"].value_or(false);
    c.level = t["launch_level"].value_or(std::string());
    c.mute = t["launch_mute"].value_or(false);
    c.game_args = t["launch_game_args"].value_or(std::string());
    c.exe_args = t["launch_exe_args"].value_or(std::string());
    c.after_launch = t["after_launch"].value_or(std::string("minimize"));
    return c;
}

// as push_crash_logs.ps1 checks it
bool ValidRepo(std::string_view repo) {
    static const std::regex form("[A-Za-z0-9][A-Za-z0-9-]*/[A-Za-z0-9._-]+");
    return repo.size() < 200 && std::regex_match(repo.begin(), repo.end(), form) && !repo.ends_with("/..") && !repo.ends_with("/.");
}

}  // namespace ae
