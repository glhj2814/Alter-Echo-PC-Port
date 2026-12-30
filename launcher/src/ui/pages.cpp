#include <imgui.h>

#include <algorithm>
#include <cstdio>

#include "core/toml_edit.h"
#include "ui/app.h"
#include "ui/widgets.h"

namespace ae::ui {

namespace {

std::string ModeText(const display::Mode& m) { return std::to_string(m.width) + " x " + std::to_string(m.height); }

const char* const kBool[] = {"false", "true"};

// the keys as src/common/keyboard.cpp has them; the game has no way to change them yet
constexpr struct {
    const char* control;
    const char* key;
} kKeys[] = {
    {"Left stick", "W A S D"}, {"Right stick", "I J K L"}, {"D-pad", "Arrow keys"}, {"A", "Space"}, {"B", "F"},
    {"X", "Q"}, {"Y", "E"}, {"RB / R1", "R"}, {"LB / L1", "T"}, {"LT / L2", "Left Shift"}, {"RT / R2", "Left Ctrl"},
    {"Left stick click", "C"}, {"Right stick click", "V"}, {"Menu / Options", "Enter"}, {"View / Create", "Tab"},
};

}  // namespace

void App::PagePlay() {
    Title("Play");
    if (!error_.empty()) Body(error_, color::kBad);
    bool good = game_.verdict == source::Verdict::Good;
    if (!has_exe_) {
        Body("AlterEcho.exe is not in the launcher's folder. Put the launcher beside it.", color::kBad);
    } else if (!game_known_) {
        Muted("Looking for your game files...");
    } else if (!good) {
        Body(game_.message);
        Gap(4);
        if (PrimaryButton("Set up game files")) OpenWizard();
    } else if (code_ == launch::Code::CannotBuild) {
        Body("The game's code has not been prepared, and the compiler folder that does it is missing. Install the port again.", color::kBad);
    } else if (running_) {
        Body("The game is running.", color::kGood);
    } else if (code_ == launch::Code::BuildsAtStart) {
        Body("The next start prepares the game's code for this PC first. That can take several minutes and needs about 1 GB of free space.");
    }
    if (has_exe_ && good && !HasRenderer()) {
        Body("No renderer is installed yet. The game needs one to draw its picture.", color::kBad);
        Gap(4);
        if (PrimaryButton("Choose the renderer")) AskRenderer();
    }
    bool ready = has_exe_ && good && HasRenderer() && code_ != launch::Code::CannotBuild && !running_;
    if (has_exe_ && (good || !game_known_)) {
        Gap(6);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {Px(44), Px(13)});
        if (PrimaryButton(running_ ? "Running###play" : "Play###play", ready)) StartGame();
        ImGui::PopStyleVar();
    }
    if (!ended_.empty()) {
        Gap(6);
        Body(ended_, color::kBad);
        if (Button("Open the log folder")) OpenInShell((exe_dir_ / "logs").wstring());
        if (!crash_.reports.empty()) {
            ImGui::SameLine();
            if (Button("See crash reports")) Show(PageId::Crash);
        }
    }

    Heading("Start options");
    Gap(2);
    bool on = config_.skip_movies;
    if (ToggleRow("Skip movies", "", on)) SetOwn("launch_skip_movies", kBool[on]);
    on = config_.widescreen;
    display::Mode mode = GameMode();
    bool wide = mode.width * 2 >= mode.height * 3;
    if (ToggleRow("Widescreen view",
                  on && !wide ? "The chosen resolution is not wide, so the picture will look squeezed. Pick a 16:9 one under Display."
                              : "Shows more to the left and right. Needs a wide resolution.",
                  on))
        SetOwn("launch_widescreen", kBool[on]);
    BeginRow("Start Game opens");
    if (ImGui::BeginCombo("##v", config_.level.empty() ? "The beginning" : config_.level.c_str())) {
        if (ListItem("The beginning", config_.level.empty())) SetOwn("launch_level", "\"\"");
        for (const std::string& level : game_.levels)
            if (ListItem(level.c_str(), level == config_.level)) SetOwn("launch_level", toml_edit::Quote(level));
        ImGui::EndCombo();
    }
    EndRow("A level by its file name, from your own copy of the game.");
    on = config_.mute;
    if (ToggleRow("Mute", "Runs the game without sound.", on)) SetOwn("launch_mute", kBool[on]);
    BeginRow("More game options");
    ImGui::InputText("##v", game_args_, sizeof(game_args_));
    if (ImGui::IsItemDeactivatedAfterEdit()) SetOwn("launch_game_args", toml_edit::Quote(game_args_));
    EndRow("The developers' own switches, such as -nomusic. Most are untested.");
    on = config_.sounds;
    if (ToggleRow("Launcher sounds", "The game's own menu sounds, here in the launcher.", on)) SetOwn("menu_sounds", kBool[on]);
    BeginRow("When the game starts");
    constexpr struct {
        const char* label;
        const char* word;
    } kAfter[] = {{"Minimize the launcher", "minimize"}, {"Keep it open", "stay"}, {"Close it", "close"}};
    const char* now = kAfter[0].label;
    for (auto& a : kAfter)
        if (config_.after_launch == a.word) now = a.label;
    if (ImGui::BeginCombo("##v", now)) {
        for (auto& a : kAfter)
            if (ListItem(a.label, now == a.label)) SetOwn("after_launch", toml_edit::Quote(a.word));
        ImGui::EndCombo();
    }
    EndRow("");
    if (host_.shortcut && host_.shortcut_ready && !host_.shortcut_ready()) {
        Muted("A desktop shortcut can be made here once the game has been prepared: its icon is drawn from your game.");
        Gap(4);
    } else if (host_.shortcut) {
        if (Button("Make a desktop shortcut")) {
            shortcut_.clear();
            shortcut_ok_ = host_.shortcut(shortcut_);
            if (shortcut_ok_) shortcut_ = "The shortcut is on your desktop.";
        }
        if (!shortcut_.empty()) Body(shortcut_, shortcut_ok_ ? color::kGood : color::kBad);
        Gap(4);
    }
    std::wstring line;
    std::string wrong;
    if (launch::Arguments(config_, line, wrong)) Muted("Starts AlterEcho.exe " + Utf8(std::wstring_view(line)));
    else Body(wrong, color::kBad);
}

void App::PageFiles() {
    Title("Game files");
    if (game_job_.Busy()) {
        Muted("Checking...");
    } else if (game_.verdict == source::Verdict::Good) {
        Body(game_.message, color::kGood);
        std::error_code ec;
        fs::path real = fs::canonical(game_.path, ec);
        Body((game_.iso ? "Disc image: " : "Folder: ") + Utf8(ec ? game_.path : real));
        if (game_.iso) Muted(SizeText(game_.bytes));
        if (!ec && real != game_.path) Muted("Used where it is, through a link in the port's folder. Keep it there.");
    } else {
        Body(game_.message, color::kBad);
        if (!game_.path.empty()) Muted(Utf8(game_.path));
    }
    Gap(8);
    if (PrimaryButton(game_.verdict == source::Verdict::Good ? "Use another copy###pick" : "Set up game files###pick", !running_)) OpenWizard();
    ImGui::SameLine();
    if (Button("Check again", !game_job_.Busy())) RefreshGame();
    ImGui::SameLine();
    fs::path assets = source::FindAssets(exe_dir_);
    if (Button("Open folder", !assets.empty())) OpenInShell(assets.wstring());
    if (running_) Muted("Close the game to change its files.");
}

const display::Monitor& App::GameMonitor() const {
    std::string device = settings::Text(settings_.Table(), "monitor");
    const display::Monitor* found = &monitors_[0];
    for (const display::Monitor& m : monitors_)
        if (m.primary) found = &m;
    for (const display::Monitor& m : monitors_)
        if (m.device == device) found = &m;
    return *found;
}

display::Mode App::GameMode() const {
    const toml::table& t = settings_.Table();
    display::Mode m{t["width"].value_or(0u), t["height"].value_or(0u)};
    return m.width && m.height ? m : GameMonitor().desktop;
}

void App::MonitorRow(const settings::Row& row) {
    auto text = [](const display::Monitor& m) {
        return std::to_string(m.number) + ": " + ModeText(m.desktop) + (m.primary ? " (primary)" : "");
    };
    const display::Monitor& now = GameMonitor();
    BeginRow(row.label);
    if (ImGui::BeginCombo("##v", text(now).c_str())) {
        for (const display::Monitor& m : monitors_)
            if (ListItem(text(m).c_str(), &m == &now) && &m != &now)
                // as the game's own panel does: the old resolution may not exist there
                SetGame({{"monitor", toml_edit::Quote(m.primary ? "" : m.device)}, {"width", "0"}, {"height", "0"}});
        ImGui::EndCombo();
    }
    EndRow(row.help);
}

void App::ResolutionRow(const settings::Row& row) {
    const display::Monitor& monitor = GameMonitor();
    if (modes_of_ != monitor.device || modes_.empty()) {
        modes_ = display::Modes(monitor.device);
        modes_of_ = monitor.device;
    }
    const toml::table& t = settings_.Table();
    bool desktop = !(t["width"].value_or(0u) && t["height"].value_or(0u));
    std::string automatic = "Desktop (" + ModeText(monitor.desktop) + ")";
    BeginRow(row.label);
    if (ImGui::BeginCombo("##v", desktop ? automatic.c_str() : ModeText(GameMode()).c_str())) {
        if (ListItem(automatic.c_str(), desktop)) SetGame({{"width", "0"}, {"height", "0"}});
        for (auto it = modes_.rbegin(); it != modes_.rend(); ++it) {
            if (*it == monitor.desktop) continue;
            if (ListItem(ModeText(*it).c_str(), !desktop && *it == GameMode()))
                SetGame({{"width", std::to_string(it->width)}, {"height", std::to_string(it->height)}});
        }
        ImGui::EndCombo();
    }
    EndRow(row.help);
}

bool App::HasRenderer() const { return std::find(installed_.begin(), installed_.end(), true) != installed_.end(); }

renderers::Id App::GameRenderer() const {
    renderers::Id id{};
    if (renderers::FromKey(settings::RendererName(settings_.Table()), id) && installed_[size_t(id)]) return id;
    if (renderers::First(exe_dir_, id)) return id;
    for (renderers::Id i : renderers::kAll)
        if (installed_[size_t(i)]) return i;
    return renderers::Id::D3D12;
}

void App::RendererRow(const settings::Row& row) {
    const renderers::Id now = GameRenderer();
    BeginRow(row.label);
    if (ImGui::BeginCombo("##v", HasRenderer() ? renderers::Name(now) : "None installed")) {
        for (renderers::Id id : renderers::kAll)
            if (installed_[size_t(id)] && ListItem(renderers::Name(id), id == now))
                SetGame({{"renderer", toml_edit::Quote(renderers::Key(id))}, {"direct3d", ""}});
        ImGui::EndCombo();
    }
    EndRow(row.help);
    if (Button("Change, add or remove a renderer...")) AskRenderer();
    Gap(8);
}

app::presets::Pick App::Recommended() const {
    return app::presets::Recommend(pc::ForPresets(pc_, GameMode(), GameMonitor().hz));
}

app::presets::Preset App::PresetNow() const { return settings::PresetOf(settings_, extras_); }

toml::table App::Shown() const {
    toml::table t = settings_.Table();
    if (!pc_known_ || PresetNow() != app::presets::Preset::Automatic) return t;
    const app::presets::Graphics g = Recommended().graphics;
    t.insert_or_assign("msaa", int64_t(g.aa.msaa));
    t.insert_or_assign("msaa_shading", g.aa.shading);
    t.insert_or_assign("ssaa", int64_t(g.aa.ssaa));
    t.insert_or_assign("post_aa", g.aa.post == 2 ? "smaa" : g.aa.post ? "fxaa" : "off");
    t.insert_or_assign("anisotropic_filtering", int64_t(g.aniso));
    t.insert_or_assign("render_percent", int64_t(g.render_percent));
    t.insert_or_assign("fps_cap", int64_t(g.fps_cap));
    if (extras_.textures) t.insert_or_assign("custom_textures", g.hd_textures);
    return t;
}

void App::UsePreset(app::presets::Preset p) {
    using app::presets::Preset;
    // not known yet: the game picks by itself when it starts
    if (p == Preset::Automatic && !pc_known_) return SetGame({{"graphics_preset", "\"automatic\""}});
    const app::presets::Graphics g = p == Preset::Automatic ? Recommended().graphics : app::presets::Values(p);
    SetGame(settings::PresetChanges(p, g, extras_));
}

void App::Recommendation(bool button) {
    if (!pc_known_) return Muted("Looking at this PC to recommend graphics settings...");
    const app::presets::Pick pick = Recommended();
    const display::Mode m = GameMode();
    std::string text = std::string("Recommended graphics for this PC: ") + app::presets::Name(pick.preset) + ", " + std::to_string(pick.fps) +
                       " frames a second at " + ModeText(m);
    if (pick.graphics.render_percent != 100) text += ", drawn at " + std::to_string(pick.graphics.render_percent) + "%";
    Body(text + ". " + pick.rule->why);
    if (PresetNow() == app::presets::Preset::Automatic) Muted("The game uses this now: its graphics preset is Automatic.");
    else if (button && Button("Use the recommended settings")) UsePreset(app::presets::Preset::Automatic);
}

void App::PresetRow(const settings::Row& row) {
    using app::presets::Preset;
    const Preset now = PresetNow();
    BeginRow(row.label);
    if (ImGui::BeginCombo("##v", app::presets::Name(now))) {
        for (int i = 0; i < app::presets::kPresets - 1; i++)
            if (ListItem(app::presets::Name(Preset(i)), Preset(i) == now)) UsePreset(Preset(i));
        ImGui::EndCombo();
    }
    EndRow((std::string(app::presets::Help(now)) + ".").c_str());
    Recommendation(true);
    Gap(8);
}

void App::AaRow(const settings::Row& row) {
    const std::vector<app::presets::AaChoice>& list = app::presets::AaChoices();
    const int now = app::presets::AaIndex(settings::GraphicsOf(Shown()).aa);
    BeginRow(row.label);
    if (ImGui::BeginCombo("##v", now < 0 ? "Custom" : list[size_t(now)].name)) {
        for (size_t i = 0; i < list.size(); i++)
            if (ListItem(list[i].name, int(i) == now)) SetGame(settings::AaChanges(list[i].aa));
        ImGui::EndCombo();
    }
    EndRow(now < 0 ? "A mix from the settings file, left as it is." : (std::string(list[size_t(now)].help) + ".").c_str());
}

void App::SettingRow(const settings::Row& row) {
    const toml::table t = Shown();
    switch (row.kind) {
        case settings::Kind::Monitor: return MonitorRow(row);
        case settings::Kind::Resolution: return ResolutionRow(row);
        case settings::Kind::Renderer: return RendererRow(row);
        case settings::Kind::Preset: return PresetRow(row);
        case settings::Kind::Aa: return AaRow(row);
        case settings::Kind::Toggle: {
            bool on = settings::Flag(t, row);
            const char* help = row.help;
            bool hdr = std::string_view(row.key) == "hdr_output";
            if (hdr && !GameMonitor().hdr) help = "Windows HDR is off on this monitor, so this does nothing until you turn it on.";
            if (ToggleRow(row.label, help, on)) SetGame({{row.key, kBool[on]}});
            return;
        }
        case settings::Kind::Percent: {
            int value = percent_ >= 0 ? percent_ : int(settings::Number(t, row));
            display::Mode m = GameMode();
            BeginRow(row.label);
            int step = value / 5;  // 20 to 200 in fives, as in the game's own panel
            if (Slider(step, 4, 40, Px(110))) percent_ = value = step * 5;
            if (ImGui::IsItemDeactivatedAfterEdit() && percent_ >= 0) SetGame({{row.key, std::to_string(percent_)}});
            if (!ImGui::IsItemActive()) percent_ = -1;
            TakeFocus();
            ImGui::SameLine();
            uint32_t part = uint32_t(value);
            ImGui::Text("%d%%  %u x %u", value, m.width * part / 100, m.height * part / 100);
            EndRow(row.help);
            return;
        }
        case settings::Kind::Choice: {
            int now = settings::OptionIndex(t, row);
            std::string label = now >= 0 ? row.options[size_t(now)].label : std::to_string(settings::Number(t, row)) + " (your own)";
            // the format matters only while textures are saved
            bool idle = std::string_view(row.key) == "texture_dump_format" && !t["dump_textures"].value_or(false);
            ImGui::BeginDisabled(idle);
            BeginRow(row.label);
            if (ImGui::BeginCombo("##v", label.c_str())) {
                for (size_t i = 0; i < row.options.size(); i++)
                    if (ListItem(row.options[i].label, int(i) == now)) SetGame({{row.key, row.options[i].literal}});
                ImGui::EndCombo();
            }
            EndRow(row.help);
            ImGui::EndDisabled();
            return;
        }
    }
}

void App::ConfirmReset(const char* id, settings::Page page) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {Px(24), Px(20)});
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, {0.5f, 0.5f});
    if (ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Set everything on this page back to the game's defaults?");
        Gap(6);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        if (Button("Keep my settings")) ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (PrimaryButton("Reset this page")) {
            SetGame(settings::Defaults(settings_.Table(), page));
            if (page == settings::Page::Graphics) UsePreset(app::presets::Preset::Automatic);
            ImGui::CloseCurrentPopup();
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

void App::PageSettings(settings::Page page) {
    constexpr const char* kTitles[] = {"Display", "Graphics", "Sound", "System", "Textures", "Controls"};
    Title(kTitles[int(page)]);
    if (!error_.empty()) Body(error_, color::kBad);
    if (!settings_.Broken().empty()) {
        Body("settings.toml cannot be read, " + settings_.Broken() + ". The game ignores the whole file and uses its defaults.", color::kBad);
        if (PrimaryButton("Rename it and start a new one")) settings_.SetAside(error_);
        return;
    }
    if (running_) Muted("The game is running. It keeps its own copy of these settings and may write over changes made here; close it first, or press F10 in the game.");
    if (page == settings::Page::Textures) {
        Body(replacements_ ? std::to_string(replacements_) + (replacements_ == 1 ? " replacement image found." : " replacement images found.") : std::string("No replacement images yet."));
        if (Button("Open the textures folder")) {
            std::error_code ec;
            fs::create_directories(exe_dir_ / "textures" / "replacement", ec);
            OpenInShell((exe_dir_ / "textures").wstring());
        }
        Gap(6);
    }
    for (const settings::Row& row : settings::Rows())
        if (row.page == page) SettingRow(row);
    Gap(6);
    if (Button("Reset this page")) ImGui::OpenPopup("reset");
    ConfirmReset("reset", page);
}

void App::PageControls() {
    PageSettings(settings::Page::Controls);
    Gap(10);
    Body("Xbox, PlayStation and Switch controllers work when you plug them in. On the keyboard the Xbox controller's buttons are:");
    Gap(4);
    if (ImGui::BeginTable("keys", 2, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, Px(220));
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, Px(220));
        for (auto& k : kKeys) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::PushStyleColor(ImGuiCol_Text, color::kMuted);
            ImGui::TextUnformatted(k.control);
            ImGui::PopStyleColor();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(k.key);
        }
        ImGui::EndTable();
    }
    Gap(4);
    Muted("These keys cannot be changed yet. F10 opens the settings inside the game.");
}

void App::PageOptional() {
    Title("HD extras");
    using State = ComponentRunner::State;
    AskPc();
    const uint32_t lines = GameMode().height;
    for (auto& c : components_) {
        ImGui::PushID(c.get());
        Component& info = c->Info();
        const std::vector<Component::Size> sizes = info.Sizes();
        const int suits = pc_known_ && !pc_.cards.empty() ? info.Suits(pc_.cards[0].memory, lines) : -1;
        if (suits >= 0 && !c->Busy()) info.Suggest(suits);
        State state = c->Poll();
        Heading(info.Name().c_str());
        Body(info.Description());
        if (state == State::Installing || state == State::Removing) {
            const Work& work = c->Progress();
            std::string text = c->Stopping() ? "Stopping..." : work.Text();
            if (!c->Stopping() && work.Fraction() >= 0) text += (text.empty() ? "" : ", ") + std::to_string(int(work.Fraction() * 100)) + "%";
            Bar(work.Fraction(), text);
            if (Button("Cancel###action", !c->Stopping())) c->Cancel();
        } else {
            if (!sizes.empty()) {
                const int now = info.Picked();
                BeginRow("Made for");
                if (ImGui::BeginCombo("##size", sizes[size_t(now)].name)) {
                    for (int i = 0; i < int(sizes.size()); i++)
                        if (ListItem((std::string(sizes[size_t(i)].name) + (i == suits ? " (recommended)" : "")).c_str(), i == now)) info.Pick(i);
                    ImGui::EndCombo();
                }
                EndRow((std::string(sizes[size_t(now)].help) + (now == suits ? " Recommended for this PC." : "")).c_str());
            }
            const std::string size = SizeText(info.DiskBytes()), update = state == State::Installed ? info.Update() : "";
            if (!update.empty()) Body(update);
            else Muted(state == State::Installed ? "Installed, takes about " + size + "." : "Not installed. Needs about " + size + " of disk space.");
            if (!c->Error().empty()) Body(c->Error(), color::kBad);
            if (state == State::Installed) {
                if (!update.empty()) {
                    std::string blocker = info.Blocker();
                    Muted(blocker.empty() ? "Needs about " + size + " of disk space." : blocker);
                    if (PrimaryButton("Update###update", blocker.empty())) c->Install();
                    ImGui::SameLine();
                }
                if (Button("Remove###action")) c->Remove();
            } else {
                std::string blocker = info.Blocker();
                if (!blocker.empty()) Muted(blocker);
                if (PrimaryButton("Install###action", blocker.empty())) c->Install();
            }
        }
        ImGui::PopID();
    }
}

void App::PageCrash() {
    Title("Crash reports");
    if (crash_.reports.empty()) {
        Body("There are no crash reports.");
    } else {
        Body(std::to_string(crash_.reports.size()) + (crash_.reports.size() == 1 ? " report" : " reports") + " in the CrashLogs folder, the newest:");
        for (size_t i = 0; i < crash_.reports.size() && i < 5; i++) {
            if (ImGui::Selectable(crash_.reports[i].c_str(), false, 0, {Px(420), 0})) OpenInShell((exe_dir_ / "CrashLogs" / Wide(crash_.reports[i])).wstring());
            TakeFocus();
        }
    }
    Gap(4);
    if (Button("Open the folder", !crash_.reports.empty())) OpenInShell((exe_dir_ / "CrashLogs").wstring());

    Heading("Sending reports");
    if (!crash_.script) {
        Body("tools\\push_crash_logs.ps1 is missing from the port's folder, so reports cannot be sent.");
        return;
    }
    Body(crash_.on ? "On: the game sends new reports to " + crash_.repo + " each time it starts." : std::string("Off: reports stay on this PC."));
    Muted("Reports go to a GitHub repository you name, with your own GitHub login (GitHub CLI). Names, folders, e-mail and IP "
          "addresses are taken out first. In a public repository anyone can read them.");
    Gap(4);
    bool busy = crash_job_.Busy();
    if (crash_.on) {
        if (Button("Turn sending off###send", !busy))
            crash_job_.Start([this, dir = exe_dir_] {
                Outcome o;
                o.ok = crash::Disable(dir, o.text);
                return o;
            });
        crash_preview_ &= busy;
    } else {
        BeginRow("Repository");
        ImGui::InputTextWithHint("##v", "owner/name", repo_, sizeof(repo_));
        EndRow("");
        if (Button("Turn sending on###send", !busy && ValidRepo(repo_)))
            crash_job_.Start([dir = exe_dir_, repo = std::string(repo_)] {
                Outcome o;
                o.ok = crash::Enable(dir, repo, o.text);
                return o;
            });
    }
    ImGui::SameLine();
    if (Button("Show what would be sent", !busy && !crash_.reports.empty())) {
        crash_preview_ = true;
        crash_job_.Start([dir = exe_dir_] {
            Outcome o;
            o.ok = crash::Preview(dir, o.text);
            return o;
        });
    }
    if (busy) Muted("Working...");
    else if (!crash_text_.empty()) {
        Gap(4);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, color::kSide);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {Px(12), Px(10)});
        float lines = float(std::count(crash_text_.begin(), crash_text_.end(), '\n') + 1);
        float h = std::min(lines * ImGui::GetTextLineHeightWithSpacing() + Px(24), Px(260));
        ImGui::BeginChild("said", {0, h}, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_HorizontalScrollbar);
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        ImGui::PushStyleColor(ImGuiCol_Text, crash_ok_ ? color::kText : color::kBad);
        ImGui::TextUnformatted(crash_text_.c_str(), crash_text_.c_str() + crash_text_.size());
        ImGui::PopStyleColor();
        ImGui::EndChild();
    }
}

void App::PageUpdates() {
    Title("Updates");
    Body(std::string("Installed version: ") + LAUNCHER_VERSION);
    if (!update::SetUp(config_)) {
        Gap(4);
        Body("Updates are not set up. The launcher does not go online.");
        Muted("To turn them on, put the port's GitHub repository after update_repo in launcher.toml, as owner/name.");
        Gap(4);
        if (Button("Open launcher.toml")) OpenInShell(own_.Path().wstring());
        return;
    }
    Muted("Releases come from github.com/" + config_.update_repo + ". Nothing about you or your PC is sent.");
    Gap(6);
    BeginRow("When the launcher starts");
    static const struct {
        const char* label;
        const char* word;
    } kModes[] = {{"Install updates", "auto"}, {"Only tell me", "ask"}, {"Do nothing", "off"}};
    const char* now = kModes[2].label;
    for (auto& m : kModes)
        if (config_.update_mode == m.word) now = m.label;
    if (ImGui::BeginCombo("##mode", now)) {
        for (auto& m : kModes)
            if (ListItem(m.label, now == m.label)) {
                SetOwn("update_mode", toml_edit::Quote(m.word));
                if (config_.update_mode != "auto") auto_update_ = false;
            }
        ImGui::EndCombo();
    }
    EndRow("");
    const update::Release& r = checked_.release;
    auto check = [&](const char* label) {
        if (!Button(label)) return;
        auto_update_ = false;
        CheckUpdate();
    };
    auto work = [&](Update state) {
        auto_update_ = false;
        WorkUpdate(state);
        AskFocus();
    };
    switch (update_) {
        case Update::Idle: check("Check for updates"); break;
        case Update::Checking: Muted("Asking GitHub..."); break;
        case Update::Checked:
            if (checked_.found == update::Found::Failed) Body(checked_.error, color::kBad);
            if (checked_.found == update::Found::UpToDate) Body("This is the newest version.", color::kGood);
            if (checked_.found == update::Found::Newer) {
                Body("Version " + r.tag + " is available.", color::kGood);
                if (!r.notes.empty()) Body(r.notes.substr(0, 4000));
                if (!r.problem.empty()) Body(r.problem, color::kBad);
                if (!update_error_.empty()) Body(update_error_, color::kBad);
                Gap(4);
                if (r.problem.empty()) {
                    std::string label = "Download" + (r.zip_bytes ? " (" + SizeText(r.zip_bytes) + ")" : std::string());
                    if (PrimaryButton(label.c_str())) work(Update::Fetching);
                    ImGui::SameLine();
                }
                if (!r.page.empty()) {
                    if (Button("Open the release page")) OpenInShell(Wide(r.page));
                    ImGui::SameLine();
                }
            }
            check("Check again");
            break;
        case Update::Fetching:
        case Update::Installing:
            Bar(update_work_->Fraction(), update_work_->Text());
            if (update_ == Update::Fetching && Button("Cancel", !update_work_->Cancelled())) update_work_->Cancel();
            break;
        case Update::Fetched:
            Body("Version " + r.tag + " is downloaded and matches its published SHA-256.", color::kGood);
            Body("Installing replaces the port's program files. Your settings, saves, textures and game files stay as they are.");
            if (running_) Muted("Close the game first.");
            Gap(4);
            if (PrimaryButton("Install", !running_)) work(Update::Installing);
            break;
        case Update::Installed:
            Body("Version " + r.tag + " is installed. Restart the launcher to finish.", color::kGood);
            Gap(4);
            if (PrimaryButton("Restart the launcher") && host_.restart) host_.restart(exe_dir_ / "AlterEchoLauncher.exe");
            break;
    }
}

}  // namespace ae::ui
