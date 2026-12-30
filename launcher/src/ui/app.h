#pragma once
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include "core/components.h"
#include "core/crash.h"
#include "core/display.h"
#include "core/game_source.h"
#include "core/launch.h"
#include "core/pc_check.h"
#include "core/renderers.h"
#include "core/settings.h"
#include "core/updater.h"

namespace ae::ui {

enum class PageId { Play, Files, Display, Graphics, Sound, System, Textures, Controls, Optional, Crash, Updates };

// what the pages need from the window; any may be empty
struct Host {
    std::function<void()> minimize, restore, quit;
    std::function<fs::path(bool folder)> pick;     // Windows' own file window, empty when closed
    std::function<bool(std::string& error)> shortcut;  // to the launcher, on the desktop
    std::function<bool()> shortcut_ready;  // the game is built and the shortcut's icon made
    std::function<void(const fs::path&)> restart;  // starts the updated launcher and closes this one
    std::function<pc::Pc()> check_pc;  // on a thread of its own
};

// one thing done off the window's thread
template <class T>
class Job {
public:
    template <class F>
    void Start(F f) {
        future_ = std::async(std::launch::async, std::move(f));
    }
    bool Busy() const { return future_.valid(); }
    bool Take(T& out) {
        if (!future_.valid() || future_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        out = future_.get();
        return true;
    }

private:
    std::future<T> future_;
};

struct Outcome {
    bool ok = false;
    std::string text;
};

class App {
public:
    App(fs::path exe_dir, Host host, std::vector<std::unique_ptr<Component>> components);
    ~App();

    void AutoUpdate();               // at the launcher's start: what update_mode says
    void Frame();                    // the whole window's content, inside an ImGui frame
    void Dropped(const fs::path& p);  // a file or folder dropped on the window
    void Show(PageId page);
    void OpenWizard();
    void AskRenderer();  // the wizard's renderer page alone
    static bool PageNamed(const std::string& name, PageId& page);
    bool Animating() const;  // something moves without input
    bool Working() const;    // closing now would cut it off

    // read by the tests
    PageId Page() const { return page_; }
    bool InWizard() const { return wizard_.open; }
    bool AtRenderer() const { return wizard_.open && wizard_.step == Step::Renderer; }
    const source::Check& Game() const { return game_; }
    const LauncherConfig& Config() const { return config_; }
    bool HasPage(PageId page) const;
    bool UpdateFound() const { return update_ == Update::Checked && checked_.found == update::Found::Newer; }
    bool UpdateInstalled() const { return update_ == Update::Installed; }

private:
    struct Entry {
        std::string name;
        fs::path path;
        bool folder;
    };
    struct Browser {
        fs::path dir;  // empty: the drives
        std::vector<Entry> entries;
        bool listed = false;
        std::string error;
    };
    enum class Step { Choose, Checking, Result, Saving, Renderer, Placing, Done };
    struct Wizard {
        bool open = false;
        Step step = Step::Choose;
        char path[2048] = "";
        source::Check check;
        std::string error;
        bool copying = false;
        Browser browser;
        // the renderer page
        bool alone = false;     // not part of a setup
        bool ready = false;     // pick and extra are filled in
        bool more = false;      // offers extra ones
        renderers::Id pick = renderers::Id::D3D11;
        renderers::Set extra{};
    };
    struct UpdateCheck {
        update::Found found = update::Found::NotSetUp;
        update::Release release;
        std::string error;
    };
    enum class Update { Idle, Checking, Checked, Fetching, Fetched, Installing, Installed };

    void Poll();
    void Keys();
    void Sidebar(float width);
    void Footer();
    void DrawPage();
    void CheckUpdate();
    void WorkUpdate(Update state);  // Fetching or Installing
    std::string UpdateLine() const;  // for the bottom of the other pages
    void PagePlay();
    void PageFiles();
    void PageSettings(settings::Page page);
    void PageControls();
    void PageOptional();
    void PageCrash();
    void PageUpdates();
    void DrawWizard();
    void WizardChoose();
    void WizardResult();
    void WizardRenderer();
    void StartRenderers();  // the page's questions, on their own threads
    void DrawBrowser(float height);
    void ListFolder(const fs::path& dir);
    void CheckPath(const fs::path& path);
    void Save(bool copy);

    void SettingRow(const settings::Row& row);
    void MonitorRow(const settings::Row& row);
    void ResolutionRow(const settings::Row& row);
    void RendererRow(const settings::Row& row);
    void PresetRow(const settings::Row& row);
    void AaRow(const settings::Row& row);
    void AskPc();                             // once, on its own thread
    app::presets::Pick Recommended() const;   // the graphics settings for this PC, once it is known
    app::presets::Preset PresetNow() const;
    toml::table Shown() const;                // the settings the game will use: with Automatic's own over the file's
    void UsePreset(app::presets::Preset p);
    void Recommendation(bool button);         // what it is and why, and a button that applies it
    bool HasRenderer() const;
    renderers::Id GameRenderer() const;  // the installed one the game will use
    const display::Monitor& GameMonitor() const;
    display::Mode GameMode() const;  // the resolution the game will use
    void SetGame(const std::vector<TomlFile::Change>& changes);
    void SetOwn(const std::string& key, const std::string& literal);
    void RefreshGame();
    void RefreshCrash();
    void StartGame();
    void ConfirmReset(const char* id, settings::Page page);

    fs::path exe_dir_;
    Host host_;
    TomlFile settings_, own_;
    LauncherConfig config_;
    PageId page_ = PageId::Play;
    std::string error_;  // shown above the page until the next change
    bool focus_side_ = false;
    unsigned nav_was_ = 0;  // the item keys or a controller had selected
    bool was_busy_input_ = false;  // a popup or field had the input in the last frame
    double next_poll_ = 0;

    source::Check game_;
    bool game_known_ = false;
    Job<source::Check> game_job_;
    launch::Code code_ = launch::Code::Ready;
    bool has_exe_ = false;
    launch::Game process_;
    bool running_ = false;
    double started_ = 0;
    std::string ended_;  // how the last run went wrong
    std::string shortcut_;  // what became of the desktop shortcut
    bool shortcut_ok_ = false;

    std::vector<display::Monitor> monitors_;
    std::string modes_of_;
    std::vector<display::Mode> modes_;
    pc::Pc pc_;
    bool pc_known_ = false;
    Job<pc::Pc> pc_job_;
    renderers::Places places_;
    bool places_known_ = false;
    Job<renderers::Places> places_job_;
    renderers::Set installed_{};
    app::presets::Extras extras_;
    Job<Outcome> renderer_job_;  // installs and removes
    int percent_ = -1;  // the slider while it is held
    size_t replacements_ = 0;

    Wizard wizard_;
    Job<source::Check> check_job_;
    Job<Outcome> save_job_;
    source::Progress save_progress_;

    crash::State crash_;
    Job<Outcome> crash_job_;
    std::string crash_text_;
    bool crash_ok_ = true, crash_preview_ = false;
    char repo_[200] = "";
    char game_args_[512] = "";

    std::vector<std::unique_ptr<ComponentRunner>> components_;

    Update update_ = Update::Idle;
    UpdateCheck checked_;
    Job<UpdateCheck> update_job_;
    Job<Outcome> install_job_;
    std::unique_ptr<Work> update_work_ = std::make_unique<Work>();
    std::string update_error_;
    bool auto_update_ = false;  // goes on by itself, step by step
};

}  // namespace ae::ui
