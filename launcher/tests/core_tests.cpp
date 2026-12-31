// core_tests <folder ending in _work>: everything below the window. The only network used is a server in this process.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>

#include "check.h"
#include "core/components.h"
#include "core/crash.h"
#include "core/download.h"
#include "core/game_icon.h"
#include "core/game_look.h"
#include "core/game_source.h"
#include "core/hd_textures.h"
#include "core/http.h"
#include "core/json.h"
#include "core/launch.h"
#include "core/settings.h"
#include "core/toml_edit.h"
#include "core/updater.h"

using namespace ae;

namespace {

fs::path g_work;

fs::path Fresh(const char* name) {
    fs::path p = g_work / name;
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p);
    return p;
}
void Put(const fs::path& p, const std::string& data) {
    fs::create_directories(p.parent_path());
    std::string error;
    if (!WriteFileAtomic(p, data, error)) std::printf("cannot write %s: %s\n", Utf8(p).c_str(), error.c_str());
}
std::string Read(const fs::path& p) {
    std::string s;
    return ReadFile(p, s) ? s : "<missing>";
}

// ---- TOML

void TomlTests() {
    SECTION("toml edits keep comments, order, unknown keys");
    std::string t = "# mine\r\nvsync = true   # tearing\r\nmystery = [1, 2]\r\nname = \"\xC3\xA9\xE2\x82\xAC\" # \xC3\xA9\r\n\r\n# about extra\r\n[extra]\r\nvsync = 5\r\n";
    std::string before = t;
    CHECK(toml_edit::Set(t, "vsync", "false"));
    CHECK(t == "# mine\r\nvsync = false   # tearing\r\n" + before.substr(before.find("mystery")));
    CHECK(toml_edit::Set(t, "name", "\"x\""));
    CHECK(t.find("name = \"x\" # \xC3\xA9\r\n") != std::string::npos);
    CHECK(toml_edit::Set(t, "msaa", "4"));
    CHECK(t.find("msaa = 4\r\n# about extra\r\n[extra]") != std::string::npos);
    CHECK(toml_edit::Remove(t, "msaa") && toml_edit::Set(t, "vsync", "true"));
    CHECK(toml_edit::Remove(t, "nothing"));
    toml::table p;
    std::string e;
    CHECK(toml_edit::Parse(t, p, e) && p["extra"]["vsync"].value_or(0) == 5 && p["mystery"].is_array());

    std::string bom = "\xEF\xBB\xBFwidth = 1";
    CHECK(toml_edit::Set(bom, "width", "1920") && bom == "\xEF\xBB\xBFwidth = 1920");
    CHECK(toml_edit::Set(bom, "height", "1080") && bom == "\xEF\xBB\xBFwidth = 1920\nheight = 1080\n");
    std::string empty;
    CHECK(toml_edit::Set(empty, "a", "1") && empty == "a = 1\n");
    std::string only = "[t]\nx = 1\n";
    CHECK(toml_edit::Set(only, "a", "1") && only == "a = 1\n[t]\nx = 1\n");
    std::string bad = "a = = 1\n";
    CHECK(!toml_edit::Set(bad, "a", "1") && bad == "a = = 1\n");
    CHECK(!toml_edit::Parse(bad, p, e) && e.starts_with("line 1"));
    CHECK(toml_edit::Quote("a\"b\\c\n") == "\"a\\\"b\\\\c\\u000A\"");
    std::string mon;
    CHECK(toml_edit::Set(mon, "monitor", toml_edit::Quote("\\\\.\\DISPLAY2")));
    CHECK(toml_edit::Parse(mon, p, e) && p["monitor"].value_or(std::string()) == "\\\\.\\DISPLAY2");
}

const settings::Row& RowOf(const char* key) {
    for (auto& r : settings::Rows())
        if (std::string_view(r.key) == key) return r;
    std::abort();
}

namespace ps = app::presets;

ps::Pc Made(const char* card, double gb, int level, uint32_t threads, uint32_t w, uint32_t h, uint32_t hz, bool integrated = false) {
    return {card, integrated, uint64_t(gb * (1ull << 30)), level, threads, w, h, hz};
}

void PresetTests() {
    SECTION("the antialiasing choices");
    const auto& list = ps::AaChoices();
    const std::string allowed = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 !$%(),-./:?";
    auto fits = [&](const char* s) { return std::string(s).find_first_not_of(allowed) == std::string::npos; };
    for (size_t i = 0; i < list.size(); i++) {
        CHECK(ps::AaIndex(list[i].aa) == int(i) && fits(list[i].name) && fits(list[i].help) && std::string(list[i].help).size() <= 58);
        CHECK(list[i].aa.alpha == (list[i].aa.msaa != 0));
    }
    CHECK(list.size() == 12 && ps::AaIndex({8, true, true, 200, 2}) == -1 && ps::AaIndex({4, false, false, 100, 0}) == 4);
    CHECK(ps::AaIndex({0, true, true, 100, 0}) == 0);

    SECTION("the presets");
    const ps::Extras none, all{true, true};
    for (int i = 0; i < ps::kPresets; i++) {
        ps::Preset p{};
        CHECK(ps::FromKey(ps::Key(ps::Preset(i)), p) && p == ps::Preset(i) && fits(ps::Name(p)) && fits(ps::Help(p)) && std::string(ps::Help(p)).size() <= 58);
        if (p != ps::Preset::Automatic && p != ps::Preset::Custom)
            CHECK(ps::Find(ps::Values(p), none) == p && ps::Find(ps::Values(p), all) == p && ps::AaIndex(ps::Values(p).aa) >= 0);
    }
    ps::Graphics g = ps::Values(ps::Preset::High);
    g.hd_textures = false;
    CHECK(ps::Find(g, none) == ps::Preset::High && ps::Find(g, all) == ps::Preset::Custom);

    SECTION("what suits a PC");
    struct Case {
        ps::Pc pc;
        ps::Preset preset;
        uint32_t cap, percent;
    };
    using P = ps::Preset;
    const Case cases[] = {
        {Made("Intel(R) UHD Graphics 770", 0.125, 121, 24, 1920, 1080, 60, true), P::Low, 1, 60},
        {Made("Intel(R) UHD Graphics 630", 0.125, 121, 12, 1920, 1080, 60, true), P::Low, 1, 50},
        {Made("NVIDIA GeForce GTX 1050", 2, 121, 8, 1920, 1080, 60), P::Medium, 1, 100},
        {Made("NVIDIA GeForce GTX 1660", 6, 121, 12, 1920, 1080, 60), P::Ultra, 1, 100},
        {Made("NVIDIA GeForce RTX 3060", 12, 121, 12, 2560, 1440, 144), P::High, 1, 100},
        {Made("NVIDIA GeForce RTX 3080", 9.8, 121, 24, 2560, 1440, 240), P::Ultra, 1, 100},
        {Made("NVIDIA GeForce RTX 3080", 9.8, 121, 24, 3840, 2160, 60), P::Ultra, 1, 100},
        {Made("NVIDIA GeForce RTX 4090", 24, 121, 32, 3840, 2160, 240), P::High, 1, 100},
        {Made("NVIDIA GeForce RTX 4090 Laptop GPU", 16, 121, 32, 2560, 1600, 240), P::Ultra, 1, 100},
        {Made("Radeon RX 580 Series", 8, 120, 12, 1920, 1080, 60), P::Ultra, 1, 100},
        {Made("Radeon RX 580 Series", 8, 120, 12, 1920, 1080, 144), P::Medium, 1, 100},
        {Made("AMD Radeon RX 6800", 16, 121, 16, 2560, 1440, 144), P::Ultra, 1, 100},
        {Made("AMD Custom GPU 0405", 1, 121, 8, 1280, 800, 60, true), P::Medium, 1, 100},
        {Made("NVIDIA GeForce RTX 6070", 16, 121, 24, 2560, 1440, 144), P::Medium, 60, 100},
        {Made("NVIDIA GeForce RTX 6070", 16, 121, 24, 1920, 1080, 60), P::Medium, 1, 100},
        {Made("NVIDIA GeForce GTX 660", 2, 110, 8, 1920, 1080, 60), P::Low, 1, 55},
        {Made("", 0, 0, 4, 0, 0, 0), P::Low, 1, 50},
        {Made("NVIDIA GeForce RTX 3080", 9.8, 121, 4, 2560, 1440, 240), P::Max, 60, 100},
        {Made("NVIDIA GeForce RTX 3080", 9.8, 121, 8, 2560, 1440, 240), P::Ultra, 120, 100},
    };
    for (const Case& c : cases) {
        const ps::Pick p = ps::Recommend(c.pc);
        const ps::Weighed w = ps::Weigh(c.pc);
        std::printf("  %-36s %4ux%-4u %3u Hz: %-9s %3u fps, scale %3u%%  (%s, score %.2f)\n", c.pc.card.c_str(), c.pc.width, c.pc.height, c.pc.hz,
                    ps::Name(p.preset), p.fps, p.graphics.render_percent, p.rule->id, w.score);
        CHECK(p.preset == c.preset && p.graphics.fps_cap == c.cap && p.graphics.render_percent == c.percent);
        CHECK(std::string(p.rule->why).ends_with("."));
    }
    {  // Ultra's own rate
        auto steady = [&](const char* card, uint32_t w, uint32_t h, uint32_t hz, uint32_t rays, uint32_t threads = 24) {
            ps::Pc pc = Made(card, 9.8, 121, threads, w, h, hz);
            pc.rays = rays;
            return ps::SteadyFps(pc);
        };
        const char* card = "NVIDIA GeForce RTX 3080";
        CHECK(steady(card, 2560, 1440, 240, 0) == 240 && steady(card, 2560, 1440, 240, 8) == 120 && steady(card, 2560, 1440, 144, 8) == 72);
        CHECK(steady(card, 3840, 2160, 60, 8) == 60 && steady(card, 3840, 2160, 240, 0) == 80 && steady(card, 3840, 2160, 144, 0) == 72);
        CHECK(steady(card, 2560, 1440, 240, 0, 8) == 120 && steady(card, 2560, 1440, 240, 0, 4) == 60);
        CHECK(steady("NVIDIA GeForce GTX 1050", 1920, 1080, 60, 0) == 60 && steady("NVIDIA GeForce GTX 1050", 1920, 1080, 75, 0) == 75);
        CHECK(steady("NVIDIA GeForce GTX 1050", 1920, 1080, 144, 0) == 72 && steady(card, 0, 0, 0, 0) == 60);
    }
    CHECK(!ps::KnownCard("NVIDIA GeForce RTX 6070") && !ps::KnownCard("RTX 30800") && ps::KnownCard("AMD Radeon(TM) RX 6800M"));

    SECTION("the presets in settings.toml");
    fs::path dir = Fresh("presets");
    TomlFile f(dir / "settings.toml");
    std::string error;
    using Changes = std::vector<TomlFile::Change>;
    const ps::Graphics ultra = ps::Values(P::Ultra);
    CHECK(settings::PresetOf(f, none) == P::Automatic);
    // the renderer the setup installs is all a new file has
    CHECK(f.Apply(settings::WithPreset(f, none, nullptr, {{"renderer", "\"d3d12\""}}), error));
    CHECK(Read(dir / "settings.toml") == "renderer = \"d3d12\"\ngraphics_preset = \"automatic\"\n" && settings::PresetOf(f, none) == P::Automatic);
    // by hand: what Automatic stood for stays, but the changed one
    CHECK(f.Apply(settings::WithPreset(f, none, &ultra, {{"anisotropic_filtering", "2"}}), error));
    CHECK(settings::PresetOf(f, none) == P::Custom && settings::GraphicsOf(f.Table()).aa.msaa == 8 && settings::GraphicsOf(f.Table()).aniso == 2);
    CHECK(f.Apply(settings::PresetChanges(P::High, ps::Values(P::High), none), error) && settings::PresetOf(f, none) == P::High);
    CHECK(settings::WithPreset(f, none, &ultra, {{"vsync", "false"}}) == Changes({{"vsync", "false"}}));
    CHECK(settings::WithPreset(f, none, &ultra, {{"custom_textures", "false"}}).size() == 1 && settings::WithPreset(f, all, &ultra, {{"custom_textures", "false"}}).size() == 2);
    CHECK(settings::Defaults(f.Table(), settings::Page::Display).empty());  // its own frame rate cap and scale stay
    CHECK(f.Apply(settings::WithPreset(f, none, &ultra, settings::AaChanges(list[1].aa)), error) && settings::PresetOf(f, none) == P::Custom);
    // an old file has no preset, and gets none by a change
    Put(dir / "settings.toml", "msaa = 4\nfps_cap = 120\n");
    f.Load();
    CHECK(settings::PresetOf(f, none) == P::Custom && ps::AaIndex(settings::GraphicsOf(f.Table()).aa) == 4);
    CHECK(f.Apply(settings::WithPreset(f, none, &ultra, {{"fps_cap", "60"}}), error) && Read(dir / "settings.toml") == "msaa = 4\nfps_cap = 60\n");
    Put(dir / "settings.toml", "graphics_preset = \"ultra\"\nmsaa = 2\n");  // changed in an editor
    f.Load();
    CHECK(settings::PresetOf(f, none) == P::Custom);
}

void SettingsTests() {
    SECTION("settings.toml");
    fs::path dir = Fresh("settings");
    TomlFile f(dir / "settings.toml");
    CHECK(!f.Exists() && f.Broken().empty());
    CHECK(settings::Flag(f.Table(), RowOf("vsync")) && settings::Number(f.Table(), RowOf("fps_cap")) == 60);
    CHECK(settings::OptionIndex(f.Table(), RowOf("display_mode")) == 0);
    CHECK(settings::RendererName(f.Table()).empty());
    std::string error;
    CHECK(settings::Defaults(f.Table(), settings::Page::Display).empty());

    Put(dir / "settings.toml", "display_mode = \"windowed\"\nfps_cap = 100 # mine\njoin_ip = \"\"\ndirect3d = 11\nmsaa = 99\n");
    CHECK(f.ReloadIfChanged() && !f.ReloadIfChanged());
    CHECK(settings::OptionIndex(f.Table(), RowOf("display_mode")) == 2);
    CHECK(settings::OptionIndex(f.Table(), RowOf("fps_cap")) == -1);
    CHECK(settings::GraphicsOf(f.Table()).aa.msaa == 8);
    CHECK(settings::RendererName(f.Table()) == "d3d11");
    CHECK(f.Apply({{"renderer", "\"vulkan\""}, {"direct3d", ""}}, error));
    CHECK(settings::RendererName(f.Table()) == "vulkan");
    CHECK(Read(dir / "settings.toml") == "display_mode = \"windowed\"\nfps_cap = 100 # mine\njoin_ip = \"\"\nmsaa = 99\nrenderer = \"vulkan\"\n");
    CHECK(f.Apply(settings::Defaults(f.Table(), settings::Page::Display), error));
    CHECK(f.Apply(settings::Defaults(f.Table(), settings::Page::Graphics), error));
    CHECK(Read(dir / "settings.toml") == "display_mode = \"borderless\"\nfps_cap = 60 # mine\njoin_ip = \"\"\nmsaa = 0\n");
    // every option of every row can be written and is read back as itself
    for (auto& r : settings::Rows())
        for (size_t i = 0; i < r.options.size(); i++) {
            CHECK(f.Apply({{r.key, r.options[i].literal}}, error));
            CHECK(settings::OptionIndex(f.Table(), r) == int(i));
        }
    // ray tracing: each on its own and off unless chosen, and no part of a preset
    Put(dir / "settings.toml", "ray_traced_shadows = \"most\"\n");
    f.Load();
    CHECK(settings::OptionIndex(f.Table(), RowOf("ray_traced_shadows")) == 0);  // as the game takes an unknown word
    Put(dir / "settings.toml", "");
    f.Load();
    for (const char* key : {"ray_tracing", "ray_traced_shadows", "ray_traced_bounce_light", "ray_traced_effect_light"}) {
        const settings::Row& row = RowOf(key);
        CHECK(row.page == settings::Page::Graphics && row.options.size() == (row.key == std::string("ray_traced_bounce_light") ? 4 : 3) &&
              settings::OptionIndex(f.Table(), row) == 0);
        CHECK(f.Apply(settings::WithPreset(f, {}, nullptr, {{key, "\"high\""}}), error));
        CHECK(Read(dir / "settings.toml") == std::string(key) + " = \"high\"\n");
        CHECK(f.Apply(settings::Defaults(f.Table(), settings::Page::Graphics), error) && settings::OptionIndex(f.Table(), row) == 0);
        Put(dir / "settings.toml", "");
        f.Load();
    }
    // a change made outside is kept
    Put(dir / "settings.toml", "other = 7\n");
    CHECK(f.Apply({{"vsync", "false"}}, error) && Read(dir / "settings.toml") == "other = 7\nvsync = false\n");
    Put(dir / "settings.toml", "vsync = \n");
    f.Load();
    CHECK(!f.Broken().empty() && !f.Apply({{"vsync", "true"}}, error) && Read(dir / "settings.toml") == "vsync = \n");
    CHECK(f.SetAside(error) && !f.Exists() && Read(dir / "settings.toml.bak") == "vsync = \n");

    toml::table t;
    CHECK(toml_edit::Parse(kNewConfig, t, error));
    LauncherConfig c = ReadConfig(t);
    CHECK((c.update_repo.empty() || ValidRepo(c.update_repo)) && c.update_mode == "auto" && c.update_asset == "AlterEcho.zip" && c.after_launch == "minimize" && !c.mute);
    CHECK(ValidRepo("owner/name") && !ValidRepo("owner") && !ValidRepo("a/b/c") && !ValidRepo("a b/c") && !ValidRepo("../..") && !ValidRepo("a/.."));
}

// ---- game files

void U32(std::string& s, size_t at, uint32_t v) { std::memcpy(&s[at], &v, 4); }

std::string FakeXbe(uint32_t title, const wchar_t* name) {
    std::string s(0x400, '\0');
    std::memcpy(&s[0], "XBEH", 4);
    U32(s, 0x104, 0x10000);
    U32(s, 0x118, 0x10200);
    U32(s, 0x208, title);
    std::memcpy(&s[0x20C], name, wcslen(name) * 2);
    return s;
}

struct Node {
    std::string name, data;
    std::vector<Node> children;
    bool dir = false;
};

// an xiso: each folder's entries as a chain of right links
void WriteDir(std::string& image, const Node& dir, uint32_t& sector, uint32_t& at, uint32_t& size) {
    std::vector<std::pair<uint32_t, uint32_t>> places;
    for (const Node& n : dir.children) {
        uint32_t s = 0, z = 0;
        if (n.dir) WriteDir(image, n, sector, s, z);
        else {
            s = sector;
            z = uint32_t(n.data.size());
            image.resize(size_t(s) * 2048);
            image += n.data;
            sector += (z + 2047) / 2048 + (z == 0);
            image.resize(size_t(sector) * 2048);
        }
        places.push_back({s, z});
    }
    std::string table;
    for (size_t i = 0; i < dir.children.size(); i++) {
        const Node& n = dir.children[i];
        size_t here = table.size();
        table.resize(here + 14);
        U32(table, here + 4, places[i].first);
        U32(table, here + 8, places[i].second);
        table[here + 12] = n.dir ? 0x10 : 0;
        table[here + 13] = char(n.name.size());
        table += n.name;
        while (table.size() % 4) table += char(0xFF);
        if (i + 1 < dir.children.size()) {
            uint16_t right = uint16_t(table.size() / 4);
            std::memcpy(&table[here + 2], &right, 2);
        }
    }
    at = sector;
    size = uint32_t(table.size());
    image.resize(size_t(at) * 2048);
    image += table;
    sector += (size + 2047) / 2048;
    image.resize(size_t(sector) * 2048);
}

std::string Iso(const Node& root) {
    std::string image(size_t(33) * 2048, '\0');
    uint32_t sector = 33, at = 0, size = 0;
    WriteDir(image, root, sector, at, size);
    std::memcpy(&image[0x10000], "MICROSOFT*XBOX*MEDIA", 20);
    std::memcpy(&image[0x10000 + 0x7EC], "MICROSOFT*XBOX*MEDIA", 20);
    U32(image, 0x10014, at);
    U32(image, 0x10018, size);
    return image;
}

Node File(std::string name, std::string data) { return {std::move(name), std::move(data), {}, false}; }
Node Dir(std::string name, std::vector<Node> children) { return {std::move(name), {}, std::move(children), true}; }

Node Disc(const std::string& xbe) {
    return Dir("", {File("default.xbe", xbe),
                    Dir("ODB Data", {Dir("ODB MEDIA", {Dir("bik", {File("a.bik", "x")}), Dir("clf", {File("L00_A1.clf", "x"), File("menuSystem.clf", "x")}),
                                                       Dir("orf", {File("a.orf", std::string(5000, 'o'))})})})});
}

void Unpack(const Node& n, const fs::path& to) {
    for (const Node& c : n.children) {
        if (c.dir) Unpack(c, to / c.name);
        else Put(to / c.name, c.data);
    }
}

void SourceTests() {
    using source::Verdict;
    SECTION("checking a copy of the game");
    fs::path dir = Fresh("source");
    CHECK(source::Examine(dir / "none.iso").verdict == Verdict::Missing);
    CHECK(source::Examine({}).verdict == Verdict::Missing);
    CHECK(source::Examine(dir).verdict == Verdict::NoGame);
    Put(dir / "text.iso", "hello");
    CHECK(source::Examine(dir / "text.iso").verdict == Verdict::NotAnImage);
    Put(dir / "a.zip", "PK");
    CHECK(source::Examine(dir / "a.zip").message.find("archive") != std::string::npos);

    std::string other = Iso(Disc(FakeXbe(0x4D530004, L"Another Game")));
    Put(dir / "other.iso", other);
    auto c = source::Examine(dir / "other.iso");
    CHECK(c.verdict == Verdict::OtherGame && c.title == "Another Game" && c.message.find("Another Game") != std::string::npos);
    std::string version = Iso(Disc(FakeXbe(source::kTitleId, L"Alter Echo")));
    Put(dir / "version.iso", version);
    c = source::Examine(dir / "version.iso");
    CHECK(c.verdict == Verdict::OtherVersion && c.message.find("different version") != std::string::npos);
    std::string error;
    CHECK(!source::Link(c, dir / "game", error));
    Put(dir / "cut.iso", version.substr(0, version.size() - 4096));
    CHECK(source::Examine(dir / "cut.iso").verdict == Verdict::Damaged);
    Put(dir / "head.iso", version.substr(0, 0x10900));
    CHECK(source::Examine(dir / "head.iso").verdict == Verdict::Damaged);
    Put(dir / "empty.iso", Iso(Dir("", {File("x.txt", "x")})));
    CHECK(source::Examine(dir / "empty.iso").verdict == Verdict::NoGame);
    Unpack(Disc(FakeXbe(source::kTitleId, L"Alter Echo")), dir / "folder");
    CHECK(source::Examine(dir / "folder").verdict == Verdict::OtherVersion);
    CHECK(source::Examine(dir / "folder" / "default.xbe").verdict == Verdict::OtherVersion);
    c = source::Examine(dir / "folder" / "ODB Data");
    CHECK(c.verdict == Verdict::NoGame && c.message.find("further up") != std::string::npos);
    Put(dir / "folder" / "default.xbe", "XBEHgarbage");
    CHECK(source::Examine(dir / "folder").verdict == Verdict::Damaged);

    std::string xbe;
    if (!ReadFile(fs::path(REAL_ASSETS) / "default.xbe", xbe)) {
        std::printf("  skipped: linking and copying need assets\\default.xbe\n");
        return;
    }
    SECTION("recording a good copy");
    Node good = Disc(xbe);
    std::string image = Iso(good), image_hash = Sha256(image.data(), image.size());
    fs::path mine = dir / "my games";
    Put(mine / "Disc.iso", image);
    Unpack(good, dir / "mine");
    c = source::Examine(mine / "Disc.iso");
    CHECK(c.verdict == Verdict::Good && c.iso && c.levels == std::vector<std::string>{"L00_A1"});
    CHECK(source::Examine(mine).verdict == Verdict::Good && source::Examine(mine).iso);
    auto folder = source::Examine(dir / "mine");
    CHECK(folder.verdict == Verdict::Good && !folder.iso && folder.levels == c.levels);

    // deep enough that no "assets" of this project is in reach
    fs::path game = dir / "1" / "2" / "3" / "4" / "5" / "game";
    fs::create_directories(game);
    CHECK(source::Current(game).verdict == Verdict::Missing);
    CHECK(source::Link(c, game, error));
    auto now = source::Current(game);
    CHECK(now.verdict == Verdict::Good && now.iso);
    CHECK(source::Link(c, game, error));  // again, where it is already
    CHECK(source::Link(folder, game, error));  // the other copy instead
    now = source::Current(game);
    CHECK(now.verdict == Verdict::Good && !now.iso && IsLink(game / "assets"));
    CHECK(source::Link(c, game, error) && source::Current(game).iso);
    CHECK(Sha256File(mine / "Disc.iso") == image_hash && fs::exists(dir / "mine" / "default.xbe"));

    source::Progress progress;
    CHECK(source::Copy(c, game, progress, error));
    CHECK(!IsLink(game / "assets") && Sha256File(game / "assets" / "Alter Echo.iso") == image_hash);
    CHECK(fs::exists(mine / "Disc.iso") && std::distance(fs::directory_iterator(mine), {}) == 1);
    // the folder is not empty now: refused, nothing lost
    CHECK(!source::Link(folder, game, error) && error.find("other files") != std::string::npos);
    CHECK(source::Current(game).verdict == Verdict::Good);
    fs::remove_all(game / "assets");
    fs::create_directories(game / "assets");
    CHECK(source::Copy(folder, game, progress, error) && !source::Current(game).iso && !fs::exists(game / "assets.part"));
    fs::remove_all(game / "assets");
    progress.cancel = true;
    CHECK(!source::Copy(folder, game, progress, error) && !fs::exists(game / "assets.part"));
    CHECK(source::Current(game).verdict == Verdict::Missing);
    progress.cancel = false;
    // the game's folder inside the player's copy
    fs::path inside = dir / "mine" / "port";
    fs::create_directories(inside);
    CHECK(!source::Copy(folder, inside, progress, error) && error.find("inside") != std::string::npos);
    CHECK(source::Link(folder, inside, error) && source::Current(inside).verdict == Verdict::Good);
    fs::remove_all(inside);
    CHECK(fs::exists(dir / "mine" / "default.xbe"));  // removing the link left the copy alone
    fs::remove_all(dir / "mine" / "ODB Data" / "ODB MEDIA" / "clf");
    CHECK(source::Examine(dir / "mine").verdict == Verdict::Incomplete);
}

// ---- starting the game

void LaunchTests() {
    SECTION("starting the game");
    LauncherConfig c;
    std::wstring line;
    std::string error;
    CHECK(launch::Arguments(c, line, error) && line.empty());
    c.mute = c.skip_movies = c.widescreen = true;
    c.level = "L04_A2";
    c.exe_args = "--instance 4";
    c.game_args = " -nomusic ";
    CHECK(launch::Arguments(c, line, error) && line == L"--mute --instance 4 --game -nomovies -16x9 -nomusic L04_A2");
    c.game_args = "a\"b";
    CHECK(!launch::Arguments(c, line, error));
    c.game_args = std::string(63, 'x');
    CHECK(!launch::Arguments(c, line, error));
    c.game_args.clear();

    fs::path dir = Fresh("launch dir");
    launch::Game g;
    CHECK(!g.Start(dir, c, error) && !error.empty());
    fs::copy_file(STUB_GAME, dir / "AlterEcho.exe");
    Put(dir / "stub_wait.txt", "1500");
    Put(dir / "stub_exit.txt", "7");
    CHECK(!launch::Running(dir));
    CHECK(g.Start(dir, c, error));
    CHECK(launch::Running(dir) && !launch::Running(g_work));
    uint32_t code = 0;
    CHECK(!g.Ended(code));
    for (int i = 0; i < 80 && !g.Ended(code); i++) Sleep(50);
    CHECK(code == 7 && !launch::Running(dir));
    std::string ran = Read(dir / "stub_ran.txt");
    CHECK(ran.find("AlterEcho.exe\" --mute --instance 4 --game -nomovies -16x9 L04_A2") != std::string::npos);
    CHECK(ran.find("launch dir") != std::string::npos);

    CHECK(launch::CodeState(dir, "") == launch::Code::CannotBuild);
    for (const char* n : {"xbe_recomp.exe", "clang.exe", "lld-link.exe"}) Put(dir / "compiler" / n, "x");
    CHECK(launch::CodeState(dir, "") == launch::Code::BuildsAtStart);
    Put(dir / "AlterEcho.dll", "x");
    fs::last_write_time(dir / "AlterEcho.dll", fs::last_write_time(dir / "AlterEcho.exe") + std::chrono::seconds(5));
    CHECK(launch::CodeState(dir, "") == launch::Code::Ready);
    Put(dir / "AlterEcho_built.txt", "1 2 abc");
    CHECK(launch::CodeState(dir, "abc") == launch::Code::BuildsAtStart);
}

// ---- crash reports

void CrashTests() {
    SECTION("crash reports, through the real script");
    fs::path dir = Fresh("crash dir");
    CHECK(crash::Read(dir).reports.empty() && !crash::Read(dir).script);
    fs::create_directories(dir / "tools");
    fs::copy_file(CRASH_SCRIPT, dir / "tools" / "push_crash_logs.ps1");
    Put(dir / "CrashLogs" / "crash_20260101_000000_1.txt", "Error at C:\\Users\\Somebody\\x\nmail me@example.com\n");
    Put(dir / "CrashLogs" / "crash_20260102_000000_1.txt", "second\n");
    auto s = crash::Read(dir);
    CHECK(s.script && !s.on && s.reports.size() == 2 && s.reports[0] == "crash_20260102_000000_1.txt");
    std::string text;
    CHECK(!crash::Enable(dir, "", text) && !crash::Enable(dir, "nonsense", text) && !crash::Enable(dir, "a/b -Push", text));
    CHECK(!crash::Read(dir).on);
    CHECK(crash::Preview(dir, text) && text.find("<user>") != std::string::npos && text.find("Somebody") == std::string::npos &&
          text.find("Nothing was sent") != std::string::npos);
    CHECK(crash::Enable(dir, "owner/name", text));
    s = crash::Read(dir);
    CHECK(s.on && s.repo == "owner/name" && s.reports.size() == 2);
    CHECK(crash::Disable(dir, text) && !crash::Read(dir).on);
}

// ---- updates

class Server {
public:
    Server() {
        WSADATA w;
        WSAStartup(MAKEWORD(2, 2), &w);
        listen_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int n = sizeof(a);
        bind(listen_, reinterpret_cast<sockaddr*>(&a), n);
        getsockname(listen_, reinterpret_cast<sockaddr*>(&a), &n);
        base = "http://127.0.0.1:" + std::to_string(ntohs(a.sin_port));
        listen(listen_, 8);
        thread_ = std::thread([this] { Loop(); });
    }
    ~Server() {
        closesocket(listen_);
        thread_.join();
        WSACleanup();
    }
    struct Page {
        int status = 200;
        std::string body, location;
        size_t cut = 0;  // sends only this much of the body
        int slow_ms = 0;  // between blocks
    };
    void Set(const std::string& path, Page p) {
        std::lock_guard l(lock_);
        pages_[path] = std::move(p);
    }
    std::string base;
    std::atomic<int> hits{0};

private:
    void Loop() {
        for (;;) {
            SOCKET s = accept(listen_, nullptr, nullptr);
            if (s == INVALID_SOCKET) return;
            hits++;
            std::string in;
            char buf[4096];
            while (in.find("\r\n\r\n") == std::string::npos) {
                int n = recv(s, buf, sizeof(buf), 0);
                if (n <= 0) break;
                in.append(buf, size_t(n));
            }
            std::string path = in.substr(std::min(in.size(), size_t(4)));
            path = path.substr(0, path.find(' '));
            Page p{404, "{}", "", 0, 0};
            {
                std::lock_guard l(lock_);
                if (auto it = pages_.find(path); it != pages_.end()) p = it->second;
            }
            std::string out = "HTTP/1.1 " + std::to_string(p.status) + " X\r\nConnection: close\r\nContent-Length: " + std::to_string(p.body.size()) + "\r\n";
            if (!p.location.empty()) out += "Location: " + p.location + "\r\n";
            out += "\r\n";
            send(s, out.data(), int(out.size()), 0);
            size_t end = p.cut ? p.cut : p.body.size();
            for (size_t i = 0; i < end; i += 65536) {
                if (send(s, p.body.data() + i, int(std::min<size_t>(65536, end - i)), 0) <= 0) break;
                if (p.slow_ms) Sleep(DWORD(p.slow_ms));
            }
            shutdown(s, SD_SEND);
            closesocket(s);
        }
    }
    SOCKET listen_;
    std::thread thread_;
    std::mutex lock_;
    std::map<std::string, Page> pages_;
};

std::string MakeZip(const fs::path& from, const fs::path& zip) {
    wchar_t system[MAX_PATH];
    GetSystemDirectoryW(system, MAX_PATH);
    RunResult r;
    fs::remove(zip);
    CHECK(Run(fs::path(system) / "tar.exe", L"-a -cf " + QuoteArg(zip.wstring()) + L" *", from, r, 60000) && r.code == 0);
    return Read(zip);
}

std::string ReleaseJson(const Server& s, const std::string& tag, const std::vector<std::pair<std::string, size_t>>& assets, const std::string& home = "") {
    std::string j = "{\"tag_name\":\"" + tag + "\",\"body\":\"Fixes\\r\\n\\u00e9\",\"html_url\":\"https://github.com/o/r/releases/1\",\"assets\":[";
    for (size_t i = 0; i < assets.size(); i++)
        j += (i ? "," : "") + ("{\"name\":\"" + assets[i].first + "\",\"size\":" + std::to_string(assets[i].second)) +
             ",\"browser_download_url\":\"" + (home.empty() ? s.base : home) + "/dl/" + assets[i].first + "\"}";
    return j + "]}";
}

void UpdateTests() {
    using update::Found;
    SECTION("versions, addresses, JSON");
    CHECK(update::CompareVersions("v1.2.0", "1.2") == 0 && update::CompareVersions("0.9.9", "0.10") < 0 && update::CompareVersions("v2", "1.9.9") > 0);
    CHECK(update::IsVersion("v1.2.3") && update::IsVersion("1") && !update::IsVersion("nightly") && !update::IsVersion("v") && !update::IsVersion("1.2-rc1"));
    CHECK(http::AllowedUrl("https://api.github.com/x") && http::AllowedUrl("http://127.0.0.1:80/") && !http::AllowedUrl("http://example.com/") &&
          !http::AllowedUrl("http://127.0.0.1.example.com/") && !http::AllowedUrl("file:///c:/x") && !http::AllowedUrl("http://127.0.0.1@example.com/"));
    json::Value v;
    CHECK(json::Parse("{\"a\":[1,-2.5e1,true,null,\"\\ud83d\\ude00\"],\"b\":{}}", v) && v["a"].items.size() == 5 && v["a"].items[1].Number() == -25 &&
          v["a"].items[4].Text() == "\xF0\x9F\x98\x80");
    CHECK(!json::Parse("{\"a\":", v) && !json::Parse("[1,]", v) && !json::Parse("{} x", v) && !json::Parse(std::string(1000, '['), v));

    SECTION("asking for updates");
    Server server;
    LauncherConfig c;
    c.update_asset = "AlterEcho.zip";
    c.update_api = server.base;
    update::Release r;
    std::string error;
    CHECK(update::Check(c, "0.1.0", r, error) == Found::NotSetUp && server.hits == 0);
    c.update_repo = "not a repo";
    CHECK(update::Check(c, "0.1.0", r, error) == Found::Failed && server.hits == 0);
    c.update_repo = "o/r";
    LauncherConfig evil = c;
    evil.update_api = "https://example.com";
    CHECK(update::Check(evil, "0.1.0", r, error) == Found::Failed);
    CHECK(update::Check(c, "0.1.0", r, error) == Found::Failed && error.find("not found") != std::string::npos && server.hits == 1);

    fs::path dir = Fresh("update dir"), next = dir / "next", game = dir / "game";
    Put(next / "AlterEcho.exe", "new game");
    Put(next / "AlterEchoLauncher.exe", "new launcher");
    Put(next / "tools" / "new.ps1", "new tool");
    Put(next / "compiler" / "x" / "y.h", "new header");
    Put(next / "settings.toml", "overwritten!");
    Put(next / "hdd" / "save", "overwritten!");
    Put(next / "assets" / "default.xbe", "overwritten!");
    std::string zip = MakeZip(next, dir / "a.zip"), hash = Sha256(zip.data(), zip.size());
    std::string latest = "/repos/o/r/releases/latest";
    auto release = [&](const std::string& tag, bool sum) {
        std::vector<std::pair<std::string, size_t>> a{{"AlterEcho.zip", zip.size()}};
        if (sum) a.push_back({"AlterEcho.zip.sha256", 80});
        server.Set(latest, {200, ReleaseJson(server, tag, a)});
    };
    server.Set("/dl/AlterEcho.zip", {200, zip});
    server.Set("/dl/AlterEcho.zip.sha256", {200, hash + "  AlterEcho.zip\n"});
    release("v0.1.0", true);
    CHECK(update::Check(c, "0.1.0", r, error) == Found::UpToDate);
    release("nightly", true);
    CHECK(update::Check(c, "0.1.0", r, error) == Found::Failed);
    server.Set(latest, {200, "<html>"});
    CHECK(update::Check(c, "0.1.0", r, error) == Found::Failed);
    server.Set(latest, {403, "{}"});
    CHECK(update::Check(c, "0.1.0", r, error) == Found::Failed && error.find("hour") != std::string::npos);

    SECTION("a missing or wrong SHA-256");
    Put(game / "AlterEcho.exe", "old game");
    Put(game / "AlterEchoLauncher.exe", "old launcher");
    Put(game / "settings.toml", "mine");
    Put(game / "hdd" / "save", "my save");
    Work work;
    release("v0.2.0", false);
    CHECK(update::Check(c, "0.1.0", r, error) == Found::Newer && r.sha256.empty() && r.problem.find("no SHA-256") != std::string::npos);
    int hits = server.hits;
    CHECK(!update::Fetch(r, game, work, error) && server.hits == hits);
    server.Set("/dl/AlterEcho.zip.sha256", {200, "not a hash"});
    release("v0.2.0", true);
    CHECK(update::Check(c, "0.1.0", r, error) == Found::Newer && !r.problem.empty() && !update::Fetch(r, game, work, error));
    server.Set("/dl/AlterEcho.zip.sha256", {200, hash + "  Another.zip\n"});
    CHECK(update::Check(c, "0.1.0", r, error) == Found::Newer && !r.problem.empty());
    server.Set("/dl/AlterEcho.zip.sha256", {200, std::string(64, 'a') + " *AlterEcho.zip\n"});
    CHECK(update::Check(c, "0.1.0", r, error) == Found::Newer && r.problem.empty());
    CHECK(!update::Fetch(r, game, work, error) && error.find("does not match") != std::string::npos);
    CHECK(!fs::exists(game / "update" / "update.zip") && !fs::exists(game / "update" / "update.zip.part") && Read(game / "AlterEcho.exe") == "old game");
    CHECK(!update::Install(r, game, work, error) && Read(game / "AlterEcho.exe") == "old game");

    SECTION("a good update");
    server.Set("/dl/AlterEcho.zip.sha256", {200, hash});
    CHECK(update::Check(c, "0.1.0", r, error) == Found::Newer && r.problem.empty() && r.sha256 == hash && r.notes == "Fixes\r\n\xC3\xA9");
    server.Set("/dl/AlterEcho.zip", {200, zip, "", zip.size() / 2});
    CHECK(!update::Fetch(r, game, work, error));
    server.Set("/dl/AlterEcho.zip", {302, "", "http://example.invalid/x"});
    CHECK(!update::Fetch(r, game, work, error));
    server.Set("/dl/AlterEcho.zip", {200, zip});
    CHECK(update::Fetch(r, game, work, error) && Read(game / "update" / "update.zip") == zip);
    Put(game / "update" / "update.zip", zip + "x");  // changed after the download
    CHECK(!update::Install(r, game, work, error) && Read(game / "AlterEcho.exe") == "old game");
    CHECK(update::Fetch(r, game, work, error));
    // a file that cannot be replaced: everything goes back
    Put(game / "tools" / "new.ps1", "old tool");
    HANDLE held = CreateFileW((game / "AlterEchoLauncher.exe").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(!update::Install(r, game, work, error) && error.find("put back") != std::string::npos);
    CHECK(Read(game / "AlterEcho.exe") == "old game" && Read(game / "tools" / "new.ps1") == "old tool" && Read(game / "AlterEchoLauncher.exe") == "old launcher");
    CloseHandle(held);
    CHECK(update::Install(r, game, work, error));
    CHECK(Read(game / "AlterEcho.exe") == "new game" && Read(game / "AlterEchoLauncher.exe") == "new launcher" &&
          Read(game / "tools" / "new.ps1") == "new tool" && Read(game / "compiler" / "x" / "y.h") == "new header");
    CHECK(Read(game / "settings.toml") == "mine" && Read(game / "hdd" / "save") == "my save" && !fs::exists(game / "assets"));
    update::CleanUp(game);
    CHECK(!fs::exists(game / "update"));
    // cut off half way: the next start puts the old files back
    Put(game / "update" / "installing", "v0.2.0");
    Put(game / "update" / "backup" / "AlterEcho.exe", "older game");
    update::CleanUp(game);
    CHECK(Read(game / "AlterEcho.exe") == "older game" && !fs::exists(game / "update"));

    SECTION("bad update files");
    auto refuse = [&](const std::string& data, const char* why) {
        server.Set("/dl/AlterEcho.zip", {200, data});
        update::Release b = r;
        b.zip_bytes = data.size();
        b.sha256 = Sha256(data.data(), data.size());
        CHECK(update::Fetch(b, game, work, error) && !update::Install(b, game, work, error));
        if (error.find(why) == std::string::npos) std::printf("  said: %s\n", error.c_str());
        CHECK(error.find(why) != std::string::npos && Read(game / "AlterEcho.exe") == "older game");
    };
    refuse("not a zip", "not a zip");
    fs::remove(next / "AlterEchoLauncher.exe");
    refuse(MakeZip(next, dir / "b.zip"), "missing from the update");
    std::string climb = zip;  // the same length: ../lterEcho.exe
    for (size_t p = 0; (p = climb.find("AlterEcho.exe", p)) != std::string::npos; p++) climb.replace(p, 3, "../");
    refuse(climb, "unsafe");

    SECTION("the shared download");
    fs::path to = dir / "got.bin";
    std::string big(4 << 20, 'b');
    server.Set("/big", {200, big, "", 0, 20});
    VerifiedDownload d{server.base + "/big", Sha256(big.data(), big.size()), 8 << 20, to};
    Work w1;
    CHECK(DownloadVerified(d, w1, error) && Read(to) == big && w1.Fraction() == 1.0f);
    d.max_bytes = 1000;
    CHECK(!DownloadVerified(d, w1, error) && !fs::exists(to));
    d.max_bytes = 8 << 20;
    Work w2;
    std::thread stop([&] {
        Sleep(200);
        w2.Cancel();
    });
    CHECK(!DownloadVerified(d, w2, error) && error == "Stopped." && !fs::exists(to) && !fs::exists(dir / "got.bin.part"));
    stop.join();
    hits = server.hits;
    for (const char* h : {"", "abc"}) {
        d.sha256 = h;
        CHECK(!DownloadVerified(d, w1, error));
    }
    CHECK(server.hits == hits);
}

// ---- optional installs

struct FakeComponent : Component {
    fs::path file;
    std::atomic<bool> hold{false}, fail{false}, crash{false};
    std::string blocker, update;
    std::string Name() const override { return "Fake"; }
    std::string Update() override { return update; }
    std::string Description() const override { return "For the test."; }
    uint64_t DiskBytes() const override { return 1 << 20; }
    bool Installed() override { return fs::exists(file); }
    std::string Blocker() override { return blocker; }
    bool Install(Work& work, std::string& error) override {
        work.Step("Making it");
        work.Report(1, 2);
        while (hold && !work.Cancelled()) Sleep(5);
        if (work.Cancelled()) return false;
        if (crash) throw std::runtime_error("it blew up");
        if (fail) {
            error = "no luck";
            return false;
        }
        Put(file, "x");
        return true;
    }
    bool Remove(Work&, std::string&) override { return fs::remove(file); }
};

void ComponentTests() {
    SECTION("optional installs");
    using State = ComponentRunner::State;
    fs::path dir = Fresh("component");
    auto wait = [](ComponentRunner& r) {
        for (int i = 0; i < 400 && r.Busy(); i++) {
            r.Poll();
            Sleep(5);
        }
        return r.Poll();
    };
    auto owned = std::make_unique<FakeComponent>();
    FakeComponent& f = *owned;
    f.file = dir / "it";
    ComponentRunner r(std::move(owned));
    CHECK(r.Poll() == State::NotInstalled && !r.Busy() && !r.Remove());
    f.blocker = "Not now";
    CHECK(!r.Install() && r.Error() == "Not now");
    f.blocker.clear();
    f.hold = true;
    CHECK(r.Install() && r.Poll() == State::Installing && !r.Install() && !r.Remove());
    for (int i = 0; i < 200 && r.Progress().Fraction() < 0; i++) Sleep(5);
    CHECK(r.Progress().Fraction() == 0.5f && r.Progress().Text() == "Making it");
    r.Cancel();
    CHECK(r.Stopping() && wait(r) == State::NotInstalled && r.Error().empty());
    f.hold = false;
    f.fail = true;
    CHECK(r.Install() && wait(r) == State::NotInstalled && r.Error() == "no luck");
    f.fail = false;
    f.crash = true;
    CHECK(r.Install() && wait(r) == State::NotInstalled && r.Error() == "it blew up");
    f.crash = false;
    CHECK(r.Install() && wait(r) == State::Installed && r.Error().empty() && !r.Install());
    f.update = "A newer one";  // an installed one can be made again, and stays when that fails
    f.fail = true;
    CHECK(r.Install() && wait(r) == State::Installed && r.Error() == "no luck");
    f.fail = false;
    CHECK(r.Install() && wait(r) == State::Installed && r.Error().empty());
    CHECK(r.Remove() && wait(r) == State::NotInstalled);
    {
        auto again = std::make_unique<FakeComponent>();
        again->file = dir / "it";
        again->hold = true;
        ComponentRunner dies(std::move(again));
        CHECK(dies.Install());
    }  // closing the launcher stops the work and waits
    CHECK(!fs::exists(dir / "it"));
}

// ---- HD textures

void Add16(std::string& s, uint32_t v) { s.append({char(v), char(v >> 8)}); }
void Add32(std::string& s, uint32_t v) { Add16(s, v), Add16(s, v >> 16); }

// a mesh with a 32x16 texture of 8 bits, a 16x16 one of 32 bits, the palette, and a 16x16 one of 32 bits as plain rows
std::string FakeMesh(uint32_t seed) {
    std::string pixels, box, mesh = "junkOTS", names("wall\0sky\0row\0", 13);
    uint32_t at[4];
    for (int image = 0; image < 4; image++) {
        at[image] = uint32_t(pixels.size());
        if (image < 3) pixels += "SWIZ";
        for (int i = 0; i < (image == 0 ? 512 : 1024); i++) pixels += char((seed = seed * 1664525 + 1013904223) >> 24);
    }
    Add16(box, 3), Add16(box, 4);
    Add32(box, 0), box += std::string(3, 1), Add32(box, 0), box += char(1), Add32(box, 7), Add32(box, 2);  // one smaller size
    Add32(box, 5), box += std::string(3, 1), Add32(box, 1), box += char(0), Add32(box, 0xFFFFFFFF);
    Add32(box, 9), box += std::string(3, 1), Add32(box, 3), box += char(0), Add32(box, 0xFFFFFFFF);
    for (uint32_t v : {32u, 16u, 8u, at[0], 16u, 16u, 32u, at[1], 16u, 16u, 32u, at[2], 16u, 16u, 32u, at[3]}) Add32(box, v);
    Add32(box, uint32_t(pixels.size()));
    box += pixels;
    Add16(mesh, 4), Add32(mesh, uint32_t(names.size()));
    mesh += names;
    Add32(mesh, 0), mesh += "SOME", Add32(mesh, 3), mesh += "abcTXBX", Add32(mesh, uint32_t(box.size()));
    return mesh + box + "DNST";
}

std::string FakeTga(int kind, int w, int h, int bits, bool down) {
    std::string s(18, '\0');
    s[1] = kind == 1;
    s[2] = char(kind);
    if (kind == 1) s[6] = 1, s[7] = 24;
    s[12] = char(w), s[14] = char(h), s[16] = char(bits), s[17] = down ? 0x20 : 0;
    for (int i = 0; kind == 1 && i < 256; i++) s.append({char(i), char(i / 2), char(255 - i)});
    for (int i = 0; i < w * h * bits / 8; i++) s += char(i * 7 + i / 64);
    return s;
}

// one BC7 block of mode 6 back to pixels
bool ReadBlock(const uint8_t* b, uint32_t px[16]) {
    int at = 0;
    auto bits = [&](int n) {
        int v = 0;
        for (int i = 0; i < n; i++, at++) v |= (b[at / 8] >> (at % 8) & 1) << i;
        return v;
    };
    if (bits(7) != 64) return false;
    int e[4][2], steps[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
    for (auto& c : e) c[0] = bits(7) * 2, c[1] = bits(7) * 2;
    for (int i = 0, low[2] = {bits(1), bits(1)}; i < 8; i++) e[i / 2][i % 2] += low[i % 2];
    for (int i = 0; i < 16; i++) {
        int s = steps[bits(i ? 4 : 3)];
        px[i] = 0;
        for (int c = 0; c < 4; c++) px[i] |= uint32_t((e[c][0] * (64 - s) + e[c][1] * s + 32) >> 6) << (8 * c);
    }
    return true;
}

double Error(const uint32_t* a, const uint32_t* b, size_t n) {  // root mean square
    double sum = 0;
    for (size_t i = 0; i < n; i++)
        for (int c = 0; c < 32; c += 8) sum += std::pow(int(a[i] >> c & 255) - int(b[i] >> c & 255), 2);
    return std::sqrt(sum / double(n * 4));
}

// every pixel four times across and down
bool FakeUpscale(const fs::path& in, const fs::path& out) {
    for (auto& e : fs::directory_iterator(in)) {
        look::Picture p, big;
        if (!hd::LoadPng(e.path(), p)) return false;
        big = {p.width * 4, p.height * 4, {}};
        for (int y = 0; y < big.height; y++)
            for (int x = 0; x < big.width; x++) big.px.push_back(p.px[size_t(y / 4) * p.width + x / 4]);
        if (!hd::SavePng(out / e.path().filename(), big)) return false;
    }
    return true;
}

void HdTests() {
    {  // a long program ends soon after stop says so
        wchar_t folder[MAX_PATH];
        GetSystemDirectoryW(folder, MAX_PATH);
        RunResult r;
        uint64_t start = GetTickCount64();
        Run(fs::path(folder) / "ping.exe", L"-n 30 127.0.0.1", folder, r, 60000, [&] { return GetTickCount64() - start > 500; });
        CHECK(GetTickCount64() - start < 10000 && r.code != 0);
    }
    SECTION("HD textures: finding them, their names");
    hd::Textures found;
    std::string mesh = FakeMesh(5);
    hd::Find("start" + mesh + "more", found);
    CHECK(found.size() == 3);
    for (auto& [key, t] : found) {
        if (t.name == "row") {  // the last 1024 bytes, R G B A
            uint32_t second;
            std::memcpy(&second, mesh.data() + mesh.size() - 4 - 1024 + 17 * 4, 4);
            CHECK(hd::Decode(t).px[17] == second);
            continue;
        }
        bool wall = t.name == "wall";
        CHECK(t.level && key == hd::Key(t) && (wall ? t.width == 32 && t.height == 16 && t.palette.size() == 256 : t.name == "sky" && t.width == 16 && t.palette.empty()));
        look::Picture p = hd::Decode(t);
        // console order: x and y take turns, x first
        auto raw = [&](size_t i) {
            uint32_t v;
            if (wall) v = t.palette[uint8_t(t.data[i])];
            else std::memcpy(&v, &t.data[i * 4], 4);
            return (v & 0xFF00FF00) | (v & 255) << 16 | (v >> 16 & 255);
        };
        CHECK(p.px[1] == raw(1) && p.px[size_t(t.width)] == raw(2) && p.px[2] == raw(4) && p.px[size_t(t.width) * 3 + 5] == raw(1 + 2 + 8 + 16));
        if (wall) CHECK(p.px[16] == raw(256));
    }
    {   // the key of plain data, from a separate Python version of the game's hash
        hd::Texture t{"", 0x0B, 4, 4, false, std::string("0123456789abcdef"), std::vector<uint32_t>(256, 0xFF102030)};
        CHECK(hd::Key(t) == 0xA7CB8BED78B7EB8Bull);
        t.format = 6, t.palette.clear(), t.width = 5, t.height = 1, t.data = "0123456789abcdefghij";
        CHECK(hd::Key(t) == 0xFD29958FC44C42A4ull);
    }
    std::string list = "AGTP", one = "XETR";
    std::string a = FakeTga(1, 32, 16, 8, true), b = FakeTga(2, 16, 16, 24, false);
    Add32(list, 0), Add32(list, 2);
    list += std::string("\0a.tga\0", 7), Add32(list, uint32_t(a.size())), list += a;
    list += std::string("\0b.tga\0", 7), Add32(list, uint32_t(b.size())), list += b;
    std::string field = "c.tga", c = FakeTga(2, 32, 32, 32, true);
    field.resize(64);
    Add32(one, 0), one += field, Add32(one, uint32_t(c.size())), one += c;
    hd::Textures pictures;
    hd::Find("x" + list + "yy" + one, pictures);
    std::string little = FakeTga(2, 12, 10, 24, true), font(8, '\0');
    size_t before = pictures.size();
    hd::AddTga("xbox_buttons_A.tga", little, pictures);
    hd::AddTga("ps2_buttons_X.tga", little, pictures);
    CHECK(pictures.size() == before);  // the controllers' buttons
    hd::AddTga("small.tga", little, pictures);
    font[4] = 3;
    font += std::string("abc\0", 4) + std::string(92, 'x') + "h";
    Add16(font, 1), Add16(font, 1), Add16(font, 2);
    font += std::string(13 + 6, 'g');
    for (int i = 0; i < 2 * 8192; i++) font += char(i / 100);
    hd::AddFont("font.off", font, pictures);
    CHECK(pictures.size() == 6);
    for (auto& [key, t] : pictures) {
        look::Picture p = hd::Decode(t);
        CHECK(!t.level);
        // the next power of two, with zeros around it
        if (t.name == "small.tga") CHECK(t.width == 16 && t.height == 16 && p.px[11] >> 24 == 255 && !p.px[12] && !p.px[160] && (p.px[16] & 255) == uint8_t(little[18 + 36 + 2]));
        if (t.name == "font.off") CHECK(t.width == 128 && t.height == 64 && (p.px[300] == 0x03FFFFFF || p.px[300] == 0x54FFFFFF));
        // rows from the bottom up are turned over; 24 bits get a full alpha
        if (t.name == "b.tga") CHECK((p.px[size_t(15) * 16] & 255) == uint8_t(b[20]) && p.px[5] >> 24 == 255);
        if (t.name == "c.tga") CHECK((p.px[33] & 255) == uint8_t(c[18 + 33 * 4 + 2]) && p.px[33] >> 24 == uint8_t(c[18 + 33 * 4 + 3]));
    }
    // broken files are passed over
    std::string all = mesh + list + one;
    for (size_t n = 0; n < all.size(); n += 37) hd::Find(all.substr(0, n), found);
    uint32_t seed = 3;
    for (int i = 0; i < 3000; i++) {
        std::string bad = all;
        for (int k = 0; k < 6; k++) bad[(seed = seed * 1664525 + 1013904223) % (k < 4 ? 120 : bad.size())] = char(seed >> 24);
        hd::Textures some;
        hd::Find(bad, some);
        for (auto& [key, t] : some) hd::Decode(t);
    }

    SECTION("HD textures: compression");
    uint32_t px[16], back[16];
    uint8_t block[16];
    double worst = 0;
    for (int i = 0; i < 2000; i++) {
        uint32_t from[2] = {(seed = seed * 1664525 + 1013904223), (seed = seed * 1664525 + 1013904223)};
        for (int k = 0; k < 16; k++) {
            px[k] = 0;
            for (int n = 0; n < 32; n += 8) px[k] |= uint32_t(((from[0] >> n & 255) * (15 - k) + (from[1] >> n & 255) * k) / 15) << n;
            if (i % 2) px[k] |= 0xFF000000;
        }
        std::swap(px[0], px[i % 16]);
        hd::EncodeBlock(px, block);
        CHECK(ReadBlock(block, back));
        worst = std::max(worst, Error(px, back, 16));
        if (i % 2) CHECK(std::all_of(back, back + 16, [](uint32_t v) { return v >> 24 == 255; }));
    }
    CHECK(worst < 3);
    for (uint32_t one_colour : {0u, 0xFFFFFFFFu, 0xFF808080u, 0x00123456u}) {
        std::fill(px, px + 16, one_colour);
        hd::EncodeBlock(px, block);
        CHECK(ReadBlock(block, back) && Error(px, back, 16) <= 1);
    }

    SECTION("HD textures: which, and putting them together");
    look::Picture flat{64, 64, std::vector<uint32_t>(4096, 0xFF203040)}, soft = flat, rock = flat;
    for (int i = 0; i < 4096; i++) {
        soft.px[size_t(i)] = 0xFF000000 | uint32_t(i % 64 + i / 64) * 0x010101;
        rock.px[size_t(i)] = 0xFF000000 | ((seed = seed * 1664525 + 1013904223) >> 26) * 0x010101 + 0x404040;
    }
    CHECK(!hd::Worth(flat) && !hd::Worth(soft) && hd::Worth(rock));
    CHECK(!hd::Worth({8, 64, std::vector<uint32_t>(rock.px.begin(), rock.px.begin() + 512)}));
    hd::Input in = hd::Prepare(rock);
    CHECK(in.alpha.px.empty() && in.colour.width == 96 && in.colour.height == 96);
    CHECK(in.colour.px[0] == rock.px[48 * 64 + 48]);  // the border goes on at the other side
    auto grow = [](const look::Picture& p) {
        look::Picture big{p.width * 4, p.height * 4, {}};
        for (int y = 0; y < big.height; y++)
            for (int x = 0; x < big.width; x++) big.px.push_back(p.px[size_t(y / 4) * p.width + x / 4]);
        return big;
    };
    hd::Texture t;
    look::Picture big;
    auto finish = [](const hd::Texture& of, const look::Picture& original, const hd::Input& input, const look::Picture& colour, const look::Picture& alpha, look::Picture& out) {
        hd::Input made{colour, alpha};
        if (!hd::Correct(of, original, input, made, 4)) return false;
        out = hd::Join(original, made, 4);
        return true;
    };
    hd::Input calm = hd::Prepare(soft);  // nothing lost and nothing invented: left alone, with the grain step too
    CHECK(finish(t, soft, calm, grow(calm.colour), {}, big) && big.px == grow(soft).px);
    t.level = true;
    CHECK(finish(t, soft, calm, grow(calm.colour), {}, big) && Error(big.px.data(), grow(soft).px.data(), big.px.size()) < 0.01);
    // a grid the original does not have is held back, its own colours stay
    look::Picture grid = grow(calm.colour);
    for (size_t i = 0; i < grid.px.size(); i++) {
        uint32_t v = grid.px[i] & 255;
        grid.px[i] = 0xFF000000 | (i % 2 ? v + 60 : v > 60 ? v - 60 : 0) * 0x010101;
    }
    CHECK(finish(t, soft, calm, grid, {}, big) && Error(big.px.data(), grow(soft).px.data(), big.px.size()) < 8);  // 60 before
    // look::Resize also blends neighbours, so even a perfect copy of noise would be 8 off
    auto average = [](const look::Picture& p) {
        look::Picture out{p.width / 4, p.height / 4, {}};
        for (int y = 0; y < p.height; y += 4)
            for (int x = 0; x < p.width; x += 4) {
                uint32_t sum[4] = {}, px = 0;
                for (int i = 0; i < 16; i++)
                    for (int c = 0; c < 4; c++) sum[c] += p.px[size_t(y + i / 4) * p.width + x + i % 4] >> (8 * c) & 255;
                for (int c = 0; c < 4; c++) px |= (sum[c] + 8) / 16 << (8 * c);
                out.px.push_back(px);
            }
        return out;
    };
    look::Picture blurred{384, 384, std::vector<uint32_t>(384 * 384, 0xFF606060)}, shrunk;
    CHECK(finish(t, rock, in, blurred, {}, big));
    shrunk = average(big);
    CHECK(Error(shrunk.px.data(), rock.px.data(), 4096) < 2);  // of about 16 before
    CHECK(finish(t, rock, in, grow(in.colour), {}, big));  // and once more after new detail was held back
    shrunk = average(big);
    CHECK(Error(shrunk.px.data(), rock.px.data(), 4096) < 2);
    t.level = false;  // not the kind that gets its grain back, but far off
    CHECK(finish(t, rock, in, blurred, {}, big));
    shrunk = average(big);
    CHECK(Error(shrunk.px.data(), rock.px.data(), 4096) < 2);
    t.level = true;
    look::Picture black{384, 384, std::vector<uint32_t>(384 * 384, 0xFF000000)};
    CHECK(!finish(t, rock, in, black, {}, big) && !finish(t, rock, in, {}, {}, big));
    look::Picture mask = flat;
    for (int i = 0; i < 4096; i++) mask.px[size_t(i)] = 0x00203040 | uint32_t(i % 64 < 20 ? 255 : 0) << 24;
    in = hd::Prepare(mask);
    CHECK(in.colour.px.empty() && finish(t, mask, in, {}, grow(in.alpha), big) && big.px == grow(mask).px);
    // the upscaler leaves a little in empty parts, which must be gone again, in the file too
    look::Picture dirty = grow(in.alpha);
    for (uint32_t& c : dirty.px) c = 0xFF000000 | std::max(c & 255, 2u) * 0x010101;
    CHECK(finish(t, mask, in, {}, dirty, big) && big.px[100 * 256 + 160] >> 24 == 0 && big.px[100 * 256 + 20] >> 24 == 255);
    for (int i = 0; i < 16; i++) px[i] = (seed = seed * 1664525 + 1013904223) >> 8;
    hd::EncodeBlock(px, block);
    CHECK(ReadBlock(block, back) && std::all_of(back, back + 16, [](uint32_t v) { return v >> 24 == 0; }));

    SECTION("HD textures: the second pass");
    CHECK(hd::Factor({"", 11, 128, 128, true, {}, {}}, hd::Detail::Lines1440) == 4);
    CHECK(hd::Factor({"", 11, 128, 128, true, {}, {}}, hd::Detail::Lines2160) == 8);
    CHECK(hd::Factor({"", 6, 1024, 128, true, {}, {}}, hd::Detail::Lines2160) == 4);  // no side above 4096
    in = hd::Prepare(rock);
    hd::Input first{grow(in.colour), {}};
    t.level = true;
    CHECK(hd::Correct(t, rock, in, first, 4) && first.colour.width == 384);
    hd::Input second = hd::Again(first);
    CHECK(second.colour.width == 192 && second.alpha.px.empty());
    second.colour = grow(second.colour);
    CHECK(hd::Correct(t, rock, first, second, 2, true) && !hd::Correct(t, rock, first, first, 2, true));
    big = hd::Join(rock, second, 8);
    CHECK(big.width == 512 && big.height == 512);
    shrunk = average(hd::Shrink({big, {}}, 2).colour);
    CHECK(Error(shrunk.px.data(), rock.px.data(), 4096) < 2);
    in = hd::Prepare(mask);  // empty stays empty at eight times too, one pixel beside the edge
    dirty = grow(hd::Shrink({grow(in.alpha), {}}, 2).colour);
    for (uint32_t& c : dirty.px) c = 0xFF000000 | std::max(c & 255, 2u) * 0x010101;
    second = {{}, dirty};
    hd::KeepEmpty(in, second, 8);
    big = hd::Join(mask, second, 8);
    CHECK(big.px[200 * 512 + 21 * 8] >> 24 == 0 && big.px[200 * 512 + 320] >> 24 == 0 && big.px[200 * 512 + 40] >> 24 == 255);

    std::string dds = hd::Dds({64, 16, std::vector<uint32_t>(1024, 0xFF405060)});
    uint32_t head[37];
    std::memcpy(head, dds.data(), sizeof(head));
    CHECK(head[3] == 16 && head[4] == 64 && head[7] == 7 && head[32] == 98);
    CHECK(dds.size() == 148 + 16 * (16 * 4 + 8 * 2 + 4 + 2 + 1 + 1 + 1));
    dds = hd::Dds({64, 16, std::vector<uint32_t>(1024, 0xFF405060)}, 3);
    std::memcpy(head, dds.data(), sizeof(head));
    CHECK(head[7] == 3 && dds.size() == 148 + 16 * (16 * 4 + 8 * 2 + 4));

    SECTION("HD textures: install, stop, remove");
    fs::path dir = Fresh("hd"), pack = dir / "textures" / "replacement";
    std::string error;
    int mode = 0;  // 1 the tool fails, 2 the player stops it, 3 it returns black
    hd::Upscaler upscaler = [&](const fs::path& from, const fs::path& to, Work& w, const std::function<void(size_t)>& done, std::string& why) {
        done(1);
        if (mode == 1) {
            why = "no graphics card";
            return false;
        }
        if (mode == 2) w.Cancel();
        if (mode == 3) return true;
        return FakeUpscale(from, to);
    };
    hd::Textures game;
    for (uint32_t i = 1; i <= 40; i++) hd::Find(FakeMesh(i), game);
    CHECK(game.size() == 120);
    hd::Reader reader = [&](hd::Textures& out, Work&, std::string&) {
        out = game;
        return true;
    };
    hd::HdTextures hd(dir, {}, upscaler, reader);
    CHECK(!hd.Installed() && hd.Blocker().empty());
    CHECK(hd.Sizes().size() == 2 && hd.Suits(10ull << 30, 2160) == 1 && hd.Suits(10ull << 30, 1440) == 0 && hd.Suits(4ull << 30, 2160) == 0);
    hd.Suggest(0);
    CHECK(hd.Picked() == 0 && hd.Update().empty());
    for (mode = 1; mode <= 3; mode++) {
        Work w;
        CHECK(!hd.Install(w, error) && !error.empty() && !hd.Installed() && fs::is_empty(dir));
    }
    mode = 0;
    // the player's own picture for one of them, the setting turned off
    std::string mine = hd::FileName(game.begin()->second);
    Put(pack / "my pictures" / mine, "mine");
    Put(dir / "settings.toml", "vsync = true\ncustom_textures = false\n");
    Work w;
    CHECK(hd.Install(w, error) && hd.Installed() && !fs::exists(hd.WorkFolder()));
    CHECK(Read(dir / "settings.toml") == "vsync = true\ncustom_textures = true\n");
    size_t files = 0;
    for (auto& e : fs::directory_iterator(hd.Folder())) files += e.path().extension() == ".dds";
    CHECK(files == 119 && !fs::exists(hd.Folder() / mine));
    const hd::Texture& last = game.rbegin()->second;
    dds = Read(hd.Folder() / hd::FileName(last));
    look::Picture want = hd::Decode(last);
    CHECK(dds.size() > 148 + 16 && ReadBlock(reinterpret_cast<const uint8_t*>(&dds[148]), px) && std::abs(int(px[5] & 255) - int(want.px[0] & 255)) < 90);
    // changed and added files are the player's
    Put(hd.Folder() / hd::FileName(last), "changed");
    Put(hd.Folder() / "notes.txt", "notes");
    CHECK(hd.Remove(w, error) && !hd.Installed() && Read(hd.Folder() / "notes.txt") == "notes" && Read(hd.Folder() / hd::FileName(last)) == "changed");
    files = 0;
    for (auto& e : fs::directory_iterator(hd.Folder())) files += e.is_regular_file();
    CHECK(files == 2 && Read(pack / "my pictures" / mine) == "mine");
    CHECK(Read(dir / "settings.toml") == "vsync = true\ncustom_textures = false\n");
    CHECK(!hd.Install(w, error) && error.find("in the way") != std::string::npos && fs::exists(hd.Folder() / "notes.txt"));
    fs::remove_all(hd.Folder());
    Put(dir / "settings.toml", "vsync = = 1\n");
    CHECK(!hd.Install(w, error) && error.starts_with("settings.toml"));
    Put(dir / "settings.toml", "vsync = true\n");
    CHECK(hd.Install(w, error) && hd.Remove(w, error) && !fs::exists(hd.Folder()) && Read(dir / "settings.toml") == "vsync = true\n");

    SECTION("HD textures: an older set gives way to a finer one");
    auto width = [](const std::string& file) {
        uint32_t v = 0;
        if (file.size() > 20) std::memcpy(&v, file.data() + 16, 4);
        return v;
    };
    auto count = [](const fs::path& folder) {
        size_t n = 0;
        std::error_code ec;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) n += it->path().extension() == ".dds";
        return n;
    };
    const std::string some_name = hd::FileName(game.begin()->second);
    const uint32_t side = uint32_t(game.begin()->second.width);
    fs::remove_all(pack);
    Put(dir / "settings.toml", "custom_textures = false\n");
    CHECK(hd.Install(w, error) && count(hd.Folder()) == 120 && width(Read(hd.Folder() / some_name)) == side * 4);
    CHECK(Read(hd.Folder() / "manifest.txt").starts_with("Alter Echo HD textures 1\nturned_on 1\n"));
    {
        hd::HdTextures now(dir, {}, upscaler, reader);  // the launcher started again, on a PC with a 4K screen
        CHECK(now.Installed());
        now.Suggest(0);
        CHECK(now.Update().empty() && now.Picked() == 0);
        now.Suggest(1);
        CHECK(!now.Update().empty() && now.DiskBytes() > hd.DiskBytes());
        for (mode = 1; mode <= 3; mode++) {  // failed and stopped ones leave the old set as it is
            Work stopped;
            CHECK(!now.Install(stopped, error) && now.Installed() && count(now.Folder()) == 120 && width(Read(now.Folder() / some_name)) == side * 4);
        }
        mode = 0;
        Put(now.Folder() / hd::FileName(last), "changed");  // the player's own since
        CHECK(now.Install(w, error) && now.Installed() && now.Update().empty() && now.Picked() == 1);
        CHECK(count(now.Folder()) == 119 && width(Read(now.Folder() / some_name)) == side * 8 && !fs::exists(now.WorkFolder()));
        CHECK(Read(pack / "~hd_old" / hd::FileName(last)) == "changed" && count(pack / "~hd_old") == 1 && !fs::exists(pack / "~hd_old" / "manifest.txt"));
        CHECK(Read(dir / "settings.toml") == "custom_textures = true\n");
        CHECK(!now.Install(w, error) && error.find("already") != std::string::npos);
    }
    fs::remove_all(pack / "~hd_old");
    {   // the finer one is there: nobody is asked to go back, but may
        hd::HdTextures now(dir, {}, upscaler, reader);
        CHECK(now.Installed() && now.Picked() == 1);
        now.Suggest(0);
        CHECK(now.Picked() == 1 && now.Update().empty());
        now.Pick(0);
        now.Suggest(1);
        CHECK(now.Picked() == 0 && !now.Update().empty());
    }
    // cut off while the sets changed places: before the new one was there, and before the old one was gone
    fs::rename(hd.Folder(), pack / "~hd_old");
    CHECK(hd::HdTextures(dir, {}, upscaler, reader).Installed() && count(hd.Folder()) == 119 && !fs::exists(pack / "~hd_old"));
    fs::copy(hd.Folder(), pack / "~hd_old");
    CHECK(hd::HdTextures(dir, {}, upscaler, reader).Installed() && count(hd.Folder()) == 119 && !fs::exists(pack / "~hd_old"));
    CHECK(hd.Remove(w, error) && !fs::exists(hd.Folder()) && Read(dir / "settings.toml") == "custom_textures = false\n");
    // a list that leads elsewhere removes nothing there
    Put(dir / "keep.dds", "keep");
    Put(hd.Folder() / "manifest.txt", "Alter Echo HD textures 1\nturned_on 0\n0000000000000000 ..\\..\\..\\keep.dds\n");
    CHECK(hd.Remove(w, error) && Read(dir / "keep.dds") == "keep");

    SECTION("HD textures: the downloaded tool");
    Server server;
    server.Set("/tool.zip", {200, "not the tool"});
    hd::HdTextures other(dir, {server.base + "/tool.zip", Sha256("x", 1), 1 << 20}, {}, reader);
    CHECK(!other.Install(w, error) && error.find("SHA-256") != std::string::npos && !fs::exists(other.WorkFolder()));
    CHECK(ValidSha256(hd::HdTextures::Official().sha256) && hd::HdTextures::Official().url.starts_with("https://github.com/"));
    Put(dir / "textures" / "hd_work" / "new" / "half.dds", "half");  // the launcher was closed by force
    hd::HdTextures next(dir, {}, upscaler, reader);
    CHECK(!fs::exists(next.WorkFolder()) && !next.Installed());
}

}  // namespace

void LookTests() {
    SECTION("the game's own look");
    fs::path dir = g_work / "look";
    fs::create_directories(dir);
    source::Check c = source::Examine(fs::path(REAL_ASSETS));
    look::Look l;
    std::string error, bytes;
    if (c.verdict != source::Verdict::Good) {
        std::printf("  skipped: needs the game in assets\n");
        return;
    }
    CHECK(look::Read(c, l, error) && l.title.width == 128 && l.icon.width == 64 && l.font.line == 40 && l.font.glyphs.size() == 128);
    CHECK(l.menu.back.width == 256 && l.menu.flames.width == 512 && l.menu.name.width == 512 && l.menu.name.height == 64);
    CHECK(l.menu.streak.width == 512 && l.menu.outline.width == 1024 && l.menu.bar.width == 32 && l.menu.knob.width == 32);
    CHECK(l.menu.move.starts_with("RIFF") && l.menu.choose.starts_with("RIFF") && l.menu.move != l.menu.choose);
    CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    CHECK(look::MakeShortcut(dir, dir, error) && fs::file_size(dir / "Alter Echo.lnk") > 100);
    CoUninitialize();

    // cut short or changed files are refused, never read past their end
    std::string xbe, font;
    ReadFile(c.path / "default.xbe", xbe);
    ReadFile(c.path / "ODB Data/ODB MEDIA/off/axaxax30pt_italics.off", font);
    look::Font f;
    look::Picture p;
    for (size_t n : {size_t(0), size_t(3), size_t(100), size_t(140), size_t(1000), font.size() - 1}) CHECK(!look::ReadFont(font.substr(0, n), f));
    for (size_t n : {size_t(0), size_t(0x110), size_t(0x400), size_t(2084864 + 100)}) CHECK(!look::ReadXbePicture(xbe.substr(0, n), "$$XTIMAGE", p));
    CHECK(!look::ReadXbePicture(xbe, "$$NONE", p));
    uint32_t seed = 1;
    for (int i = 0; i < 300; i++) {
        std::string bad = font;
        for (int k = 0; k < 8; k++) bad[(seed = seed * 1664525 + 1013904223) % 1800] = char(seed >> 24);
        look::ReadFont(bad, f);
    }
    fs::create_directories(dir / "empty");
    c.path = dir / "empty";
    CHECK(!look::Read(c, l, error) && !error.empty());
}

void IconTests() {
    SECTION("the desktop icon");
    fs::path dir = g_work / "icon", file = dir / look::kIconFile;
    fs::create_directories(dir);
    std::string error, ico;
    // without a game: pictures made here, the file they give, and what damaged ones do
    std::vector<look::Picture> made;
    for (int n : icon::kSizes) made.push_back({n, n, std::vector<uint32_t>(size_t(n) * n, 0x80FF8040)});
    CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)));
    ico = icon::File(made, false);
    CoUninitialize();
    auto opens = [&](const fs::path& p) {
        bool all = true;
        for (int n : icon::kSizes) {
            HICON icon = HICON(LoadImageW(nullptr, p.c_str(), IMAGE_ICON, n, n, LR_LOADFROMFILE));
            ICONINFO info{};
            BITMAP bm{};
            all = all && icon && GetIconInfo(icon, &info) && GetObjectW(info.hbmColor, sizeof(bm), &bm) && bm.bmWidth == n;
            DeleteObject(info.hbmColor);
            DeleteObject(info.hbmMask);
            DestroyIcon(icon);
        }
        return all;
    };
    Put(file, ico);
    CHECK(opens(file) && icon::Current(dir) && ico.find("PNG") != std::string::npos);
    for (int n : {16, 23, 256}) {
        HICON icon = HICON(icon::Handle(ico, n));
        CHECK(icon);
        DestroyIcon(icon);
    }
    for (size_t n : {size_t(0), size_t(5), size_t(30), size_t(200)}) CHECK(!icon::Handle(ico.substr(0, n), 256));
    Put(file, ico.substr(0, ico.size() / 2));
    CHECK(!icon::Current(dir));
    std::string other = ico;
    other[500] ^= 1;
    Put(file, other);
    CHECK(!icon::Current(dir));
    CHECK(icon::File(made, true) != ico);
    Put(file, icon::File(made, true));
    CHECK(!icon::Current(dir));  // the plain one is drawn anew at the next start

    source::Check none;
    CHECK(!icon::Make(none, dir, error) && !error.empty());
    icon::Maker idle;
    CHECK(!idle.Poll(none, dir) && !idle.Settled());

    source::Check c = source::Examine(fs::path(REAL_ASSETS));
    if (c.verdict != source::Verdict::Good) {
        std::printf("  the drawing is skipped: needs the game in assets\n");
        return;
    }
    // not before the game is built, then at once, and again when it is gone
    fs::remove(file);
    Put(dir / "AlterEcho.exe", "exe");
    icon::Maker maker;
    CHECK(!maker.Poll(c, dir) && !maker.Settled() && !fs::exists(file));
    Sleep(50);
    Put(dir / "AlterEcho.dll", "dll");
    for (int round = 0; round < 2; round++) {
        bool done = false;
        for (int i = 0; i < 1200 && !done; i++, Sleep(50)) done = maker.Poll(c, dir);
        CHECK(done && maker.Settled() && icon::Current(dir) && opens(file));
        CHECK(fs::file_size(file) < 400 << 10);
        std::string first = ico;
        ReadFile(file, ico);
        CHECK(!round || first == ico);  // the same copy gives the same file
        fs::remove(file);
    }
    icon::Art art;
    CHECK(icon::ReadArt(c, art, error));
    CHECK(art.body.bones.size() == 47 && art.body.indices.size() == 2824 * 3 && art.head.vertices.size() == 2192 && art.helmet.vertices.size() == 353 && art.blade.bones.empty());
    std::vector<look::Picture> drawn = icon::Draw(art);
    CHECK(drawn.size() == std::size(icon::kSizes));
    for (const look::Picture& p : drawn) {  // clear in a corner, solid in the middle
        CHECK(p.px[0] >> 24 < 40 && p.px[size_t(p.height / 2) * p.width + p.width / 2] >> 24 == 255);
    }

    // the game's art damaged: today's small pictures take its place
    Put(dir / "copy" / "default.xbe", Read(c.path / "default.xbe"));
    fs::path font = "ODB Data/ODB MEDIA/off/axaxax30pt_italics.off";
    Put(dir / "copy" / font, Read(c.path / font));
    source::Check poor = c;
    poor.iso = false;
    poor.path = dir / "copy";
    CHECK(icon::Make(poor, dir, error) && !error.empty() && opens(file) && !icon::Current(dir));

    // cut short or changed models are refused or drawn, never read past their end
    std::string all = Read(c.path / "ODB Data/ODB MEDIA/orf/preload_data_xbox.orf");
    size_t name = all.find(std::string("\3\0\0\0nevin.ots\0", 14)), from = all.rfind("TNOJ", name), to = all.find("DNST", name) + 8;
    std::string piece = all.substr(from, to - from);
    icon::Model m;
    CHECK(icon::ReadModel(piece, "nevin.ots", m) && !icon::ReadModel(piece, "evin.ots", m));
    size_t begin = piece.find("HSMX");
    for (size_t n : {size_t(0), begin, begin + 9, begin + 60, begin + 400, begin + 2000, begin + 200000, piece.size() - 9})
        CHECK(!icon::ReadModel(piece.substr(0, n), "nevin.ots", m));
    uint32_t seed = 7;
    int read = 0;
    for (int i = 0; i < 400; i++) {
        std::string bad = piece;
        for (int k = 0; k < 4; k++) {
            size_t area = i % 3 == 0 ? 1800 : i % 3 == 1 ? 480000 : bad.size() - begin;  // the tables, the numbers, the pictures too
            seed = seed * 1664525 + 1013904223;
            bad[begin + (uint64_t(seed) * area >> 32)] = char(seed >> 3);
        }
        icon::Model damaged;
        if (!icon::ReadModel(bad, "nevin.ots", damaged)) continue;
        if (read++ % 40 == 0) {
            art.body = damaged;
            CHECK(icon::Draw(art).size() == std::size(icon::kSizes));
        }
    }
    CHECK(read > 0);
    std::printf("  %d of 400 damaged models could still be read\n", read);
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 2 || !std::string(argv[1]).ends_with("_work")) {
        std::puts("core_tests <folder ending in _work, which it empties>");
        return 2;
    }
    g_work = fs::absolute(argv[1]);
    fs::create_directories(g_work);
    TomlTests();
    SettingsTests();
    PresetTests();
    SourceTests();
    LaunchTests();
    CrashTests();
    UpdateTests();
    ComponentTests();
    HdTests();
    LookTests();
    IconTests();
    return Finish();
}
