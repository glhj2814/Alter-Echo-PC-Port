#pragma once
#include <string>
#include <string_view>
#include <vector>

#include <toml++/toml.hpp>

#include "app/presets.h"
#include "core/util.h"

namespace ae {

// a TOML file changed key by key; every change is written at once, on top of what is in the file at that moment
class TomlFile {
public:
    explicit TomlFile(fs::path path) : path_(std::move(path)) { Load(); }
    const fs::path& Path() const { return path_; }
    void Load();
    bool ReloadIfChanged();  // the game or an editor wrote it
    bool Exists() const { return exists_; }
    const std::string& Broken() const { return broken_; }  // why the file cannot be read, empty when it can
    const toml::table& Table() const { return table_; }
    // key, TOML literal; an empty literal removes the key
    using Change = std::pair<std::string, std::string>;
    bool Apply(const std::vector<Change>& changes, std::string& error);
    // moves an unreadable file to <name>.bak so a new one can start
    bool SetAside(std::string& error);

private:
    fs::path path_;
    std::string text_;
    toml::table table_;
    std::string broken_;
    bool exists_ = false;
    fs::file_time_type time_{};
};

// What the game reads from settings.toml, by its own rules (sdk/runtime/app/settings.cpp, panel.cpp)
namespace settings {

enum class Page { Display, Graphics, Sound, System, Textures, Controls };
enum class Kind { Toggle, Choice, Percent, Monitor, Resolution, Renderer, Preset, Aa };

struct Option {
    const char* label;
    const char* literal;
};
struct Row {
    Page page;
    Kind kind;
    const char* key;
    const char* label;
    const char* help;
    const char* fallback;  // the game's default as a literal; empty: it picks one itself when the key is missing
    std::vector<Option> options;
};
const std::vector<Row>& Rows();

bool Flag(const toml::table& t, const Row& row);
int64_t Number(const toml::table& t, const Row& row);
// the row's option in use, -1 for a value of the player's own
int OptionIndex(const toml::table& t, const Row& row);
std::string RendererName(const toml::table& t);  // d3d11, d3d12, vulkan, or empty: automatic
std::string Text(const toml::table& t, std::string_view key);

// the graphics presets (sdk/runtime/app/presets.h), over several keys
app::presets::Graphics GraphicsOf(const toml::table& t);
uint32_t RaysOf(const toml::table& t);  // app::presets::Pc::rays; only DirectX 12, the default, has them
app::presets::Preset PresetOf(const TomlFile& file, const app::presets::Extras& have);  // no file: a new player's Automatic
std::vector<TomlFile::Change> AaChanges(const app::presets::Aa& aa);
std::vector<TomlFile::Change> PresetChanges(app::presets::Preset p, const app::presets::Graphics& g, const app::presets::Extras& have);
// what else to write with a change by hand: a preset's setting makes it Custom, over what Automatic stands for here
// (null: not known yet), and a new file starts with Automatic. A file without a preset gets none
std::vector<TomlFile::Change> WithPreset(const TomlFile& file, const app::presets::Extras& have, const app::presets::Graphics* automatic,
                                         std::vector<TomlFile::Change> changes);

// a page's keys back to the game's defaults; only those the file has, a missing key already means the default
std::vector<TomlFile::Change> Defaults(const toml::table& t, Page page);

}  // namespace settings

// the launcher's own file beside the EXE, launcher.toml
struct LauncherConfig {
    std::string update_repo;
    std::string update_api;
    std::string update_asset;
    std::string update_mode;  // auto, ask, off: what happens when the launcher starts
    std::string update_done;  // the release installed by itself last
    bool skip_movies = false;
    bool widescreen = false;
    std::string level;
    bool mute = false;
    std::string game_args;
    std::string exe_args;
    bool sounds = true;        // the menu's, in the launcher
    std::string after_launch;  // minimize, stay, close
};
LauncherConfig ReadConfig(const toml::table& t);
extern const char kNewConfig[];  // a first launcher.toml
bool ValidRepo(std::string_view repo);  // owner/name

}  // namespace ae
