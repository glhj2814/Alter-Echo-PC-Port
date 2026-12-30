#include <windows.h>

#include <imgui.h>

#include <algorithm>
#include <cstdio>

#include "ui/app.h"
#include "ui/widgets.h"

namespace ae::ui {

void App::OpenWizard() {
    wizard_ = {};
    wizard_.open = true;
    error_.clear();
    AskFocus();
    std::error_code ec;
    fs::path start = game_.path.empty() ? exe_dir_ : game_.path.parent_path();
    ListFolder(fs::is_directory(start, ec) ? start : fs::path());
}

void App::Dropped(const fs::path& p) {
    if (save_job_.Busy() || check_job_.Busy() || renderer_job_.Busy() || running_) return;
    if (!wizard_.open) OpenWizard();
    CheckPath(p);
}

void App::CheckPath(const fs::path& path) {
    if (check_job_.Busy()) return;
    std::snprintf(wizard_.path, sizeof(wizard_.path), "%s", Utf8(path).c_str());
    wizard_.step = Step::Checking;
    wizard_.error.clear();
    check_job_.Start([path] { return source::Examine(path); });
}

void App::ListFolder(const fs::path& dir) {
    Browser& b = wizard_.browser;
    b.dir = dir;
    b.entries.clear();
    b.error.clear();
    b.listed = true;
    if (dir.empty()) {
        DWORD drives = GetLogicalDrives();
        for (int i = 0; i < 26; i++) {
            std::wstring root = {wchar_t(L'A' + i), L':', L'\\'};
            if (!(drives >> i & 1)) continue;
            UINT type = GetDriveTypeW(root.c_str());
            if (type != DRIVE_NO_ROOT_DIR && type != DRIVE_UNKNOWN) b.entries.push_back({Utf8(std::wstring_view(root)), root, true});
        }
        return;
    }
    std::error_code ec;
    for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        DWORD a = GetFileAttributesW(it->path().c_str());
        if (a != INVALID_FILE_ATTRIBUTES && (a & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))) continue;
        std::error_code ignored;
        bool folder = it->is_directory(ignored);
        std::string name = Utf8(it->path().filename()), low = Lower(name);
        if (folder || low.ends_with(".iso") || low == "default.xbe") b.entries.push_back({name, it->path(), folder});
    }
    if (ec) b.error = "This folder cannot be opened: " + LastErrorText(uint32_t(ec.value()));
    std::sort(b.entries.begin(), b.entries.end(), [](const Entry& x, const Entry& y) {
        return x.folder != y.folder ? !x.folder : _wcsicmp(x.path.c_str(), y.path.c_str()) < 0;  // files first: they are what is looked for
    });
}

void App::DrawBrowser(float height) {
    Browser& b = wizard_.browser;
    Muted(b.dir.empty() ? "This PC" : Utf8(b.dir));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, color::kSide);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {Px(8), Px(8)});
    // one list for each folder, so a new one starts at its top
    ImGui::BeginChild(("list" + Utf8(b.dir)).c_str(), {0, height}, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    fs::path go;
    bool leave = false;
    if (!b.dir.empty()) {
        leave = ImGui::Selectable("Up one folder");
        TakeFocus();
    }
    if (!b.error.empty()) Body(b.error, color::kBad);
    fs::path file;
    for (const Entry& e : b.entries) {
        ImGui::PushID(&e);
        ImGui::PushStyleColor(ImGuiCol_Text, e.folder ? color::kText : color::kAccent);
        if (ImGui::Selectable((e.name + (e.folder && !b.dir.empty() ? "\\" : "")).c_str())) (e.folder ? go : file) = e.path;
        TakeFocus();
        ImGui::PopStyleColor();
        ImGui::PopID();
    }
    ImGui::EndChild();
    if (leave) {
        ListFolder(b.dir.parent_path() == b.dir ? fs::path() : b.dir.parent_path());
        AskFocus();
    } else if (!go.empty()) {
        ListFolder(fs::path(go));
        AskFocus();
    } else if (!file.empty()) {
        CheckPath(fs::path(file));
    }
}

void App::WizardChoose() {
    Body("This port comes without the game. Pick your own copy of Alter Echo for the original Xbox (USA version): its disc image "
         "(.iso), or the folder with its extracted files. It is only read, never changed.");
    Gap(4);
    ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x - Px(110), Px(100)));
    bool enter = ImGui::InputTextWithHint("##path", "Type or paste a location, or drop the file on this window", wizard_.path,
                                          sizeof(wizard_.path), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    std::string typed = wizard_.path;
    typed.erase(std::remove(typed.begin(), typed.end(), '"'), typed.end());  // Copy as path adds them
    if (Button("Check") || enter) CheckPath(Wide(typed));

    float below = ImGui::GetFrameHeightWithSpacing() + Px(8);
    float list = ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeightWithSpacing() - below;
    DrawBrowser(std::max(list, Px(140)));

    std::error_code ec;
    const fs::path dir = wizard_.browser.dir;
    if (Button("Use this folder", !dir.empty())) CheckPath(dir);
    if (host_.pick) {
        ImGui::SameLine();
        if (Button("Browse files...")) {
            if (fs::path p = host_.pick(false); !p.empty()) CheckPath(p);
        }
        ImGui::SameLine();
        if (Button("Browse folders...")) {
            if (fs::path p = host_.pick(true); !p.empty()) CheckPath(p);
        }
    }
    ImGui::SameLine();
    if (Button("Later")) {
        wizard_.open = false;
        AskFocus();
    }
}

void App::Save(bool copy) {
    wizard_.step = Step::Saving;
    wizard_.copying = copy;
    wizard_.error.clear();
    save_progress_.done = save_progress_.total = 0;
    save_progress_.cancel = false;
    save_job_.Start([this, copy, check = wizard_.check, dir = exe_dir_] {
        Outcome o;
        o.ok = copy ? source::Copy(check, dir, save_progress_, o.text) : source::Link(check, dir, o.text);
        return o;
    });
}

void App::WizardResult() {
    const source::Check& c = wizard_.check;
    bool good = c.verdict == source::Verdict::Good;
    const char* title = "This copy cannot be used";
    if (good) title = "This copy works";
    if (c.verdict == source::Verdict::OtherVersion) title = "This is a different version of the game";
    if (c.verdict == source::Verdict::OtherGame) title = "This is a different game";
    Body(title, good ? color::kGood : color::kBad);
    Body(c.message);
    Gap(4);
    Muted(Utf8(c.path));
    if (c.iso && c.bytes) Muted("Disc image, " + SizeText(c.bytes));
    if (!c.sha256.empty() && !good) Muted("SHA-256 of default.xbe: " + c.sha256);
    if (!wizard_.error.empty()) {
        Gap(4);
        Body(wizard_.error, color::kBad);
    }
    Gap(10);
    if (!good) {
        if (PrimaryButton("Pick another copy")) {
            wizard_.step = Step::Choose;
            AskFocus();
        }
        return;
    }
    if (PrimaryButton("Use it where it is")) Save(false);
    Muted("Takes no space. Keep the copy where it is; the port only remembers the location.");
    Gap(6);
    std::string label = c.iso ? "Copy it to the port's folder (" + SizeText(c.bytes) + ")" : "Copy it to the port's folder";
    if (Button(label.c_str())) Save(true);
    Muted("Needs the space a second time, but you can then move or delete the original.");
    Gap(6);
    if (Button("Pick another copy")) {
        wizard_.step = Step::Choose;
        AskFocus();
    }
}

void App::AskPc() {
    if (!pc_known_ && !pc_job_.Busy())
        pc_job_.Start([check = host_.check_pc] { return check ? check() : pc::Pc{}; });
}

void App::StartRenderers() {
    AskPc();  // the PC stays what it is; what is installed is looked at each time
    wizard_.ready = false;
    places_known_ = false;
    if (!places_job_.Busy()) places_job_.Start([dir = exe_dir_] { return renderers::Look(dir); });
}

void App::AskRenderer() {
    if (wizard_.open && wizard_.step == Step::Placing) return;
    wizard_ = {};
    wizard_.open = wizard_.alone = true;
    wizard_.step = Step::Renderer;
    error_.clear();
    AskFocus();
    StartRenderers();
}

void App::WizardRenderer() {
    using renderers::Id;
    if (!pc_known_ || !places_known_) {
        Body("Looking at this PC...");
        Bar(-1, "Asking the graphics drivers what they can do. Nothing leaves this PC.");
        return;
    }
    const pc::Rule* best = pc::Recommend(pc_);
    auto usable = [&](Id id) { return pc::Runs(pc_, id).runs && (places_[size_t(id)].stored || places_[size_t(id)].state == renderers::State::Ready); };
    if (!wizard_.ready) {
        wizard_.ready = true;
        bool found = false;
        auto pick = [&](Id id) {
            if (!found && usable(id)) wizard_.pick = id, found = true;
        };
        if (HasRenderer()) pick(GameRenderer());
        if (best) pick(best->pick);
        for (Id id : renderers::kAll) pick(id);
        for (Id id : renderers::kAll) wizard_.extra[size_t(id)] = usable(id) && installed_[size_t(id)] && id != wizard_.pick;
        wizard_.more = std::find(wizard_.extra.begin(), wizard_.extra.end(), true) != wizard_.extra.end();
        AskFocus();
    }
    if (!wizard_.error.empty()) Body(wizard_.error, color::kBad);
    Body("The renderer draws the game's picture with your graphics card. One is enough, and all three show the same game. "
         "You can change it later under Graphics.");
    Muted("Found on this PC:\n" + pc::Summary(pc_));
    if (wizard_.alone && !settings_.Exists()) Recommendation(false);
    Gap(6);
    bool any = false;
    for (Id id : renderers::kAll) {
        const renderers::Place& place = places_[size_t(id)];
        const bool can = usable(id), recommended = best && best->pick == id;
        any |= can;
        ImGui::BeginDisabled(!can);
        if (GetTheme().menu) ImGui::PushFont(GetTheme().menu);
        if (ImGui::RadioButton(renderers::Name(id), can && wizard_.pick == id)) wizard_.pick = id;
        if (GetTheme().menu) ImGui::PopFont();
        if (wizard_.pick == id) TakeFocus();
        ImGui::EndDisabled();
        if (recommended) {
            ImGui::SameLine();
            ImGui::TextColored(color::kAccent, "Recommended");
        }
        if (installed_[size_t(id)]) {
            ImGui::SameLine();
            ImGui::TextColored(color::kMuted, "Installed");
        }
        ImGui::Indent(Px(32));
        const pc::Fit fit = pc::Runs(pc_, id);
        if (!fit.runs) Muted("Does not run here. " + fit.why_not);
        else if (!can) Muted("Its files are missing from the renderer_store folder. Install the port again.");
        else if (place.state == renderers::State::Broken) Muted("Its installed files are damaged or old and will be replaced.");
        else if (recommended) Muted(best->why);
        else if (id == Id::D3D12) Muted("For graphics cards from about 2015 on.");
        else if (id == Id::D3D11) Muted("Runs on the widest range of graphics cards.");
        else Muted("Works with a current driver. The picture can stutter briefly just after a level loads.");
        ImGui::Unindent(Px(32));
    }
    if (!any) {
        Gap(4);
        Body("No renderer can run on this PC as it is. A new driver from the maker of your graphics card may change that.", color::kBad);
    }
    int others = 0;
    for (Id id : renderers::kAll) others += id != wizard_.pick && usable(id);
    if (others) {
        Gap(4);
        ImGui::Checkbox("Optional: install another one too, to switch in the game while it runs", &wizard_.more);
        ImGui::Indent(Px(32));
        if (wizard_.more)
            for (Id id : renderers::kAll)
                if (id != wizard_.pick && usable(id)) ImGui::Checkbox((std::string(renderers::Name(id)) + "##extra").c_str(), &wizard_.extra[size_t(id)]);
        ImGui::Unindent(Px(32));
    }
    Gap(8);
    renderers::Set wanted{};
    bool same = true;
    for (Id id : renderers::kAll) {
        size_t i = size_t(id);
        wanted[i] = id == wizard_.pick || (wizard_.more && wizard_.extra[i] && usable(id));
        same &= wanted[i] == installed_[i] && (!wanted[i] || places_[i].state == renderers::State::Ready);
    }
    if (running_) Muted("Close the game to change its renderer.");
    if (PrimaryButton(same ? "Use it###place" : "Install###place", any && !running_)) {
        wizard_.step = Step::Placing;
        wizard_.error.clear();
        renderer_job_.Start([dir = exe_dir_, wanted, first = wizard_.pick] {
            Outcome o;
            o.ok = renderers::Apply(dir, wanted, first, o.text);
            return o;
        });
    }
    ImGui::SameLine();
    if (Button(wizard_.alone ? "Cancel" : "Later")) {
        wizard_.open = false;
        AskFocus();
    }
}

void App::DrawWizard() {
    if (wizard_.alone) {
        Title("Choose the renderer");
        if (wizard_.step == Step::Renderer) WizardRenderer();
        else Body("Installing the renderer...");
        return;
    }
    constexpr const char* kSteps[] = {"Step 1 of 4: your copy of the game", "Step 1 of 4: your copy of the game",
                                      "Step 2 of 4: where to keep it",      "Step 2 of 4: where to keep it",
                                      "Step 3 of 4: choose the renderer",   "Step 3 of 4: choose the renderer",
                                      "Step 4 of 4: done"};
    Title("Set up Alter Echo");
    bool bad = wizard_.step == Step::Result && wizard_.check.verdict != source::Verdict::Good;
    Muted(kSteps[bad ? 0 : int(wizard_.step)]);
    Gap(6);
    switch (wizard_.step) {
        case Step::Choose: WizardChoose(); break;
        case Step::Checking:
            Body("Checking your copy...");
            Muted(wizard_.path);
            break;
        case Step::Result: WizardResult(); break;
        case Step::Saving: {
            uint64_t done = save_progress_.done, total = save_progress_.total;
            Body(wizard_.copying ? "Copying the game..." : "Saving the location...");
            if (!wizard_.copying) break;
            Bar(total ? float(double(done) / double(total)) : -1.0f, total ? SizeText(done) + " of " + SizeText(total) : std::string("Measuring"));
            if (Button("Cancel", !save_progress_.cancel)) save_progress_.cancel = true;
            break;
        }
        case Step::Renderer: WizardRenderer(); break;
        case Step::Placing: Body("Installing the renderer..."); break;
        case Step::Done:
            Body("Your game files are ready.", color::kGood);
            Body("You can change the picture, sound and start options next, or just play.");
            Gap(6);
            Recommendation(true);
            Gap(6);
            if (PrimaryButton("Continue")) {
                wizard_.open = false;
                Show(PageId::Play);
                AskFocus();
            }
            break;
    }
}

}  // namespace ae::ui
