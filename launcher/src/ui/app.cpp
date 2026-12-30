#include "ui/app.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cstring>

#include "core/toml_edit.h"
#include "ui/widgets.h"

namespace ae::ui {

namespace {

struct PageInfo {
    PageId id;
    const char* key;  // --page
    const char* label;
    const char* group;  // above it, null: none
};
constexpr PageInfo kPages[] = {
    {PageId::Play, "play", "Play", nullptr},
    {PageId::Files, "files", "Game files", nullptr},
    {PageId::Display, "display", "Display", "Settings"},
    {PageId::Graphics, "graphics", "Graphics", nullptr},
    {PageId::Sound, "sound", "Sound", nullptr},
    {PageId::System, "system", "System", nullptr},
    {PageId::Textures, "textures", "Textures", nullptr},
    {PageId::Controls, "controls", "Controls", nullptr},
    {PageId::Optional, "optional", "HD extras", "More"},
    {PageId::Crash, "crash", "Crash reports", "More"},
    {PageId::Updates, "updates", "Updates", nullptr},
};

}  // namespace

App::App(fs::path exe_dir, Host host, std::vector<std::unique_ptr<Component>> components)
    : exe_dir_(std::move(exe_dir)), host_(std::move(host)), settings_(exe_dir_ / "settings.toml"), own_(exe_dir_ / "launcher.toml") {
    if (!own_.Exists()) {
        WriteFileAtomic(own_.Path(), kNewConfig, error_);
        own_.Load();
    }
    config_ = ReadConfig(own_.Table());
    if (!own_.Broken().empty()) error_ = "launcher.toml cannot be read, " + own_.Broken() + ". The launcher's own options are at their defaults.";
    std::snprintf(game_args_, sizeof(game_args_), "%s", config_.game_args.c_str());
    for (auto& c : components) components_.push_back(std::make_unique<ComponentRunner>(std::move(c)));
    monitors_ = display::Monitors();
    RefreshCrash();
    std::snprintf(repo_, sizeof(repo_), "%s", crash_.repo.c_str());
    RefreshGame();
    AskFocus();
}

App::~App() {
    save_progress_.cancel = true;
    update_work_->Cancel();
}

bool App::HasPage(PageId page) const { return page != PageId::Optional || !components_.empty(); }

bool App::PageNamed(const std::string& name, PageId& page) {
    for (const PageInfo& p : kPages)
        if (name == p.key) {
            page = p.id;
            return true;
        }
    return false;
}

void App::Show(PageId page) {
    if (!HasPage(page)) return;
    if (page == PageId::Display || page == PageId::System || page == PageId::Graphics) monitors_ = display::Monitors();
    if (page == PageId::Display || page == PageId::Graphics) AskPc();
    if (page == PageId::Textures) {
        replacements_ = 0;
        std::error_code ec;
        for (auto& e : fs::recursive_directory_iterator(exe_dir_ / "textures" / "replacement", ec)) {
            std::string ext = Lower(Utf8(e.path().extension()));
            replacements_ += ext == ".png" || ext == ".dds";
        }
    }
    if (page == PageId::Crash) RefreshCrash();
    if (page != page_) error_.clear();
    page_ = page;
}

bool App::Working() const {
    // a download can be cut off, and must not keep the player from playing
    bool busy = save_job_.Busy() || (install_job_.Busy() && update_ == Update::Installing) || renderer_job_.Busy();
    for (auto& c : components_) busy |= c->Busy();
    return busy;
}

bool App::Animating() const {
    return Working() || install_job_.Busy() || game_job_.Busy() || check_job_.Busy() || crash_job_.Busy() || update_job_.Busy() || pc_job_.Busy() ||
           places_job_.Busy();
}

void App::RefreshGame() {
    std::error_code ec;
    has_exe_ = fs::exists(exe_dir_ / launch::kGameExe, ec);
    installed_ = renderers::Installed(exe_dir_);
    extras_ = app::presets::Installed(exe_dir_);
    if (!game_job_.Busy()) game_job_.Start([dir = exe_dir_] { return source::Current(dir); });
}

void App::RefreshCrash() { crash_ = crash::Read(exe_dir_); }

void App::SetGame(const std::vector<TomlFile::Change>& changes) {
    error_.clear();
    app::presets::Graphics automatic;
    if (pc_known_) automatic = Recommended().graphics;
    settings_.Apply(settings::WithPreset(settings_, extras_, pc_known_ ? &automatic : nullptr, changes), error_);
}

void App::SetOwn(const std::string& key, const std::string& literal) {
    error_.clear();
    own_.Apply({{key, literal}}, error_);
    config_ = ReadConfig(own_.Table());
}

void App::Poll() {
    if (game_job_.Take(game_)) {
        code_ = launch::CodeState(exe_dir_, game_.xbe_sha1);
        // the first start: nothing to play yet
        if (!game_known_ && game_.verdict != source::Verdict::Good) OpenWizard();
        else if (!game_known_ && has_exe_ && !HasRenderer() && !wizard_.open) AskRenderer();
        game_known_ = true;
    }
    if (pc_job_.Take(pc_)) pc_known_ = true;
    if (places_job_.Take(places_)) places_known_ = true;
    if (check_job_.Take(wizard_.check)) {
        wizard_.step = Step::Result;
        AskFocus();
    }
    Outcome out;
    if (save_job_.Take(out)) {
        // another copy of the game keeps the renderer
        wizard_.step = !out.ok ? Step::Result : HasRenderer() ? Step::Done : Step::Renderer;
        wizard_.error = out.text;
        if (wizard_.step == Step::Renderer) StartRenderers();
        AskFocus();
        RefreshGame();
    }
    if (renderer_job_.Take(out)) {
        installed_ = renderers::Installed(exe_dir_);
        wizard_.error = out.text;
        if (out.ok) SetGame({{"renderer", toml_edit::Quote(renderers::Key(wizard_.pick))}, {"direct3d", ""}});
        if (!out.ok) {
            wizard_.step = Step::Renderer;
            StartRenderers();
        } else if (wizard_.alone) {
            wizard_.open = false;
            error_ = settings_.Broken().empty() ? error_ : "The renderer is installed, but settings.toml cannot be read.";
        } else {
            wizard_.step = Step::Done;
        }
        AskFocus();
    }
    if (crash_job_.Take(out)) {
        crash_ok_ = out.ok;
        crash_text_ = out.text;
        RefreshCrash();
    }
    if (update_job_.Take(checked_)) {
        update_ = Update::Checked;
        if (page_ == PageId::Updates) AskFocus();
        // a release whose launcher still calls itself older would be installed over and over
        auto_update_ = auto_update_ && config_.update_mode == "auto" && UpdateFound() && checked_.release.problem.empty() &&
                       checked_.release.tag != config_.update_done;
        if (auto_update_) WorkUpdate(Update::Fetching);
    }
    if (install_job_.Take(out)) {
        bool installing = update_ == Update::Installing;
        update_ = out.ok ? (installing ? Update::Installed : Update::Fetched) : Update::Checked;
        update_error_ = out.text;
        if (page_ == PageId::Updates) AskFocus();
        if (!out.ok) auto_update_ = false;
        if (auto_update_ && update_ == Update::Installed) {
            auto_update_ = false;
            SetOwn("update_done", toml_edit::Quote(checked_.release.tag));
            if (host_.restart) host_.restart(exe_dir_ / "AlterEchoLauncher.exe");
        }
    }
    for (auto& c : components_) c->Poll();

    uint32_t code = 0;
    if (process_.Ended(code) && code != 0) {
        char text[128];
        std::snprintf(text, sizeof(text), "The game closed with an error (code 0x%08X).", code);
        ended_ = text;
        RefreshCrash();
    }
    double now = ImGui::GetTime();
    if (now < next_poll_) return;
    next_poll_ = now + 1.0;
    settings_.ReloadIfChanged();
    if (own_.ReloadIfChanged()) config_ = ReadConfig(own_.Table());
    bool was = running_;
    running_ = launch::Running(exe_dir_);
    installed_ = renderers::Installed(exe_dir_);
    extras_ = app::presets::Installed(exe_dir_);
    if (was && !running_) {
        if (config_.after_launch == "minimize" && host_.restore) host_.restore();
        RefreshGame();
    }
    // never while the game runs or something else is being set up
    if (auto_update_ && update_ == Update::Fetched && !running_ && !was && !wizard_.open && !Animating()) WorkUpdate(Update::Installing);
}

void App::AutoUpdate() {
    if (!update::SetUp(config_) || update_ != Update::Idle || (config_.update_mode != "auto" && config_.update_mode != "ask")) return;
    auto_update_ = true;
    CheckUpdate();
}

void App::CheckUpdate() {
    update_ = Update::Checking;
    update_error_.clear();
    update_job_.Start([c = config_] {
        UpdateCheck u;
        u.found = update::Check(c, LAUNCHER_VERSION, u.release, u.error);
        return u;
    });
}

void App::WorkUpdate(Update state) {
    update_ = state;
    update_error_.clear();
    update_work_ = std::make_unique<Work>();
    install_job_.Start([this, state, r = checked_.release, dir = exe_dir_] {
        Outcome o;
        o.ok = state == Update::Fetching ? update::Fetch(r, dir, *update_work_, o.text) : update::Install(r, dir, *update_work_, o.text);
        return o;
    });
}

std::string App::UpdateLine() const {
    const std::string& tag = checked_.release.tag;
    switch (update_) {
        case Update::Checked: return UpdateFound() ? "Version " + tag + " is available, see Updates." : "";
        case Update::Fetching: return "Downloading version " + tag + ". You can go on playing.";
        case Update::Fetched: return auto_update_ && running_ ? "Version " + tag + " is installed when you close the game." : "Version " + tag + " is ready, see Updates.";
        case Update::Installing: return "Installing version " + tag + ". The launcher starts again when it is done.";
        case Update::Installed: return "Version " + tag + " is installed. Start the launcher again.";
        default: return "";
    }
}

void App::StartGame() {
    if (Working()) return;
    ended_.clear();
    error_.clear();
    if (!process_.Start(exe_dir_, config_, error_)) return;
    running_ = true;
    next_poll_ = started_ = ImGui::GetTime();
    next_poll_ += 1.0;
    if (config_.after_launch == "close" && host_.quit) host_.quit();
    else if (config_.after_launch == "minimize" && host_.minimize) host_.minimize();
}

// LB / RB and Ctrl+Page Up / Down turn the pages, B and Escape go back
void App::Keys() {
    using namespace ImGui;
    bool back = !was_busy_input_ && (IsKeyPressed(ImGuiKey_Escape, false) || IsKeyPressed(ImGuiKey_GamepadFaceRight, false));
    if (wizard_.open) {
        if (!back) return;
        if (wizard_.step == Step::Result) {
            wizard_.step = Step::Choose;
            AskFocus();
        } else if (wizard_.step == Step::Choose || wizard_.step == Step::Renderer || wizard_.step == Step::Done) {
            wizard_.open = false;
            AskFocus();
        }
        return;
    }
    if (back) focus_side_ = true;
    if (was_busy_input_) return;
    bool ctrl = GetIO().KeyCtrl;
    int step = int(IsKeyPressed(ImGuiKey_GamepadR1, false) || (ctrl && IsKeyPressed(ImGuiKey_PageDown, false))) -
               int(IsKeyPressed(ImGuiKey_GamepadL1, false) || (ctrl && IsKeyPressed(ImGuiKey_PageUp, false)));
    if (!step) return;
    int n = int(std::size(kPages)), at = 0;
    while (kPages[at].id != page_) at++;
    do at = (at + step + n) % n;
    while (!HasPage(kPages[at].id));
    Show(kPages[at].id);
    Chosen();
    AskFocus();
    GetCurrentContext()->NavDisableHighlight = false;
}

void App::Sidebar(float width) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, color::kSide);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {Px(10), Px(12)});
    ImGui::BeginChild("side", {width, 0}, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImDrawList* list = ImGui::GetWindowDrawList();
    auto middle = [&](const char* text) {
        ImVec2 at = ImGui::GetCursorScreenPos();
        return ImVec2{std::round(at.x + (ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(text).x) * 0.5f), at.y};
    };
    auto caption = [&](const char* text) {
        if (GetTheme().small_) ImGui::PushFont(GetTheme().small_);
        ShadowText(list, middle(text), color::kMuted, text);
        Gap(ImGui::GetTextLineHeight() / GetTheme().scale);
        if (GetTheme().small_) ImGui::PopFont();
    };
    caption("Unofficial PC port");
    Gap(4);
    std::string group;
    for (const PageInfo& p : kPages) {
        if (!HasPage(p.id)) continue;
        if (p.group && group != p.group) {
            group = p.group;
            Gap(8);
            caption(p.group);
        }
        bool open = p.id == page_;
        if (GetTheme().menu) ImGui::PushFont(GetTheme().menu);
        ImVec2 at = ImGui::GetCursorScreenPos(), text = middle(p.label);
        float h = ImGui::GetFrameHeight();
        // the row is the game's: only its text shows, bright on the open page and pulsing on the selected one
        for (ImGuiCol c : {ImGuiCol_Header, ImGuiCol_HeaderHovered, ImGuiCol_HeaderActive, ImGuiCol_Text, ImGuiCol_NavHighlight})
            ImGui::PushStyleColor(c, ImVec4(0, 0, 0, 0));
        bool hit = ImGui::Selectable(p.label, open, 0, {0, h});
        ImGui::PopStyleColor(5);
        const ImGuiContext& g = *ImGui::GetCurrentContext();
        bool selected = ImGui::IsItemHovered() || (ImGui::IsItemFocused() && !g.NavDisableHighlight);
        if (open || selected) {
            ImVec2 end = ImGui::GetItemRectMax(), begin = ImGui::GetItemRectMin();
            float half = (end.x - begin.x) * 0.5f;
            ImVec4 glow = color::kAccent, none = glow;
            glow.w = open ? 0.45f : 0.22f, none.w = 0;
            ImU32 x = ImGui::GetColorU32(glow), o = ImGui::GetColorU32(none);
            list->AddRectFilledMultiColor(begin, {begin.x + half, end.y}, o, x, x, o);  // a streak of light behind it
            list->AddRectFilledMultiColor({begin.x + half, begin.y}, end, x, o, o, x);
        }
        ShadowText(list, {text.x, at.y + (h - ImGui::GetTextLineHeight()) * 0.5f}, selected ? Pulse() : open ? color::kText : color::kIdle, p.label);
        if (hit) {
            Chosen();
            Show(p.id);
            AskFocus();
        }
        if (open && focus_side_) {
            ImGui::FocusItem();
            ImGui::GetCurrentContext()->NavDisableHighlight = false;
            focus_side_ = false;
        }
        if (GetTheme().menu) ImGui::PopFont();
    }
    ImGui::EndChild();
}

void App::Footer() {
    bool pad = ImGui::GetCurrentContext()->NavInputSource == ImGuiInputSource_Gamepad;  // what was used last
    bool ps = GetTheme().playstation;
    ImVec2 room = ImGui::GetWindowSize();
    ImGui::SetCursorPosY(std::round((room.y - ImGui::GetTextLineHeight()) * 0.5f));
    std::string update = page_ == PageId::Updates ? std::string() : UpdateLine();
    if (!update.empty() && !wizard_.open) return Muted(update);
    if (pad) {
        DrawHint({Hint::Dpad}, "Move");
        DrawHint({ps ? Hint::Cross : Hint::XboxA}, "Select");
        DrawHint({ps ? Hint::Circle : Hint::XboxB}, wizard_.open ? "Back" : "Menu");
        if (!wizard_.open) DrawHint({ps ? Hint::L1 : Hint::XboxLB, ps ? Hint::R1 : Hint::XboxRB}, "Page");
    } else {
        if (ImGui::GetContentRegionAvail().x > Px(600)) DrawHint({Hint::Arrows}, "Move");  // no room in a small window
        DrawHint({Hint::Enter}, "Select");
        DrawHint({Hint::Esc}, wizard_.open ? "Back" : "Menu");
        if (!wizard_.open) DrawHint({Hint::Ctrl, Hint::PageUp, Hint::PageDown}, "Page");
    }
}

void App::DrawPage() {
    switch (page_) {
        case PageId::Play: return PagePlay();
        case PageId::Files: return PageFiles();
        case PageId::Display: return PageSettings(settings::Page::Display);
        case PageId::Graphics: return PageSettings(settings::Page::Graphics);
        case PageId::Sound: return PageSettings(settings::Page::Sound);
        case PageId::System: return PageSettings(settings::Page::System);
        case PageId::Textures: return PageSettings(settings::Page::Textures);
        case PageId::Controls: return PageControls();
        case PageId::Optional: return PageOptional();
        case PageId::Crash: return PageCrash();
        case PageId::Updates: return PageUpdates();
    }
}

void App::Frame() {
    Poll();
    Keys();
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                        ImGuiWindowFlags_NoBringToFrontOnFocus;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::Begin("launcher", nullptr, kFlags);
    ImGui::PopStyleVar();
    const float banner = Px(88);
    Backdrop(vp->WorkPos, vp->WorkSize, banner);
    ImGui::SetCursorPosY(banner);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
    if (!wizard_.open) {
        Sidebar(Px(210));
        ImGui::SameLine();
    }
    ImGui::BeginGroup();
    ImGui::PopStyleVar();
    float footer = ImGui::GetTextLineHeight() + Px(26);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, color::kPanel);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {Px(36), Px(20)});
    // a page of its own for each, so each keeps its place
    std::string id = wizard_.open ? "wizard" + std::to_string(int(wizard_.step)) : "page" + std::to_string(int(page_));
    ImGui::BeginChild(id.c_str(), {0, -footer}, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    if (wizard_.open) DrawWizard();
    else DrawPage();
    ImGui::EndChild();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {Px(36), 0});
    ImGui::BeginChild("footer", {0, 0}, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar();
    Footer();
    ImGui::EndChild();
    ImGui::EndGroup();
    ImGui::End();
    bool was = was_busy_input_;
    was_busy_input_ = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) || ImGui::IsAnyItemActive();
    // the game's sound for another row, when keys or a controller went there
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    if (g.NavId != nav_was_) {
        if (nav_was_ && !was && g.NavInputSource != ImGuiInputSource_Mouse && !g.NavDisableHighlight && GetTheme().sound &&
            (g.NavMoveDir != ImGuiDir_None || g.NavMoveDirForDebug != ImGuiDir_None))
            GetTheme().sound(false);
        nav_was_ = g.NavId;
    }
}

}  // namespace ae::ui
