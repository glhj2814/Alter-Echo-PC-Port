// ui_tests <folder ending in _work>: the real pages without a window, driven by keys, a mouse and a virtual controller
#include <windows.h>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <stdexcept>

#include "check.h"
#include "ui/app.h"
#include "ui/gamepad.h"
#include "ui/widgets.h"

using namespace ae;
using namespace ae::ui;

namespace {

fs::path g_dir;
std::unique_ptr<App> g_app;
std::unique_ptr<Gamepads> g_pads;

void Frame(int n = 1) {
    while (n--) {
        ImGuiIO& io = ImGui::GetIO();
        io.DeltaTime = 1.0f / 60;
        if (g_pads) g_pads->Update(true);
        ImGui::NewFrame();
        g_app->Frame();
        ImGui::Render();
    }
}
void Key(ImGuiKey k, ImGuiKey mod = ImGuiKey_None) {
    ImGuiIO& io = ImGui::GetIO();
    if (mod) io.AddKeyEvent(mod, true);
    io.AddKeyEvent(k, true);
    Frame(3);
    io.AddKeyEvent(k, false);
    if (mod) io.AddKeyEvent(mod, false);
    Frame(3);
}
void Settle() {
    for (int i = 0; i < 400; i++) {
        Frame();
        if (!g_app->Animating()) break;
        Sleep(5);
    }
    Frame(3);
}
std::string Text(const fs::path& p) {
    std::string s;
    ReadFile(p, s);
    return s;
}
bool Focused() { return ImGui::GetCurrentContext()->NavId != 0 && !ImGui::GetCurrentContext()->NavDisableHighlight; }

struct Fake : Component {
    std::string Name() const override { return "Fake extra"; }
    std::string Description() const override { return "For the test."; }
    uint64_t DiskBytes() const override { return 5 << 20; }
    bool Installed() override { return fs::exists(g_dir / "extra"); }
    bool Install(Work& w, std::string&) override {
        w.Step("Working");
        for (int i = 0; i < 20 && !w.Cancelled(); i++) {
            w.Report(uint64_t(i), 20);
            Sleep(5);
        }
        std::string e;
        return !w.Cancelled() && WriteFileAtomic(g_dir / "extra", "x", e);
    }
    bool Remove(Work&, std::string&) override { return fs::remove(g_dir / "extra"); }
};

// a PC with a current card on which Vulkan does not run
pc::Pc MadePc() {
    pc::Pc p;
    p.windows = 10;
    p.build = 22631;
    p.d3d11 = p.d3d12 = p.vk = pc::Asked::Answered;
    pc::Card c;
    c.name = "Test card";
    c.memory = 8ull << 30;
    c.d3d11 = c.d3d12 = 121;
    p.cards.push_back(c);
    return p;
}
bool Installed(renderers::Id id) { return renderers::Installed(g_dir)[size_t(id)]; }

void Open(bool component) {
    std::vector<std::unique_ptr<Component>> list;
    if (component) list.push_back(std::make_unique<Fake>());
    g_app.reset();
    Host host;
    host.check_pc = MadePc;
    g_app = std::make_unique<App>(g_dir, host, std::move(list));
    Settle();
}

}  // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 2 || !std::string(argv[1]).ends_with("_work")) return 2;
    std::error_code ec;
    fs::path work = fs::absolute(argv[1]);
    fs::remove_all(work, ec);
    // deep enough that no "assets" of this project is in reach
    g_dir = work / "1" / "2" / "3" / "4" / "5" / "game";
    fs::create_directories(g_dir);
    fs::copy_file(STUB_GAME, g_dir / "AlterEcho.exe");

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1060, 720};
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    unsigned char* px;
    int w, h;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    ApplyStyle(1.0f);

    SECTION("first start: the wizard opens, Escape leaves it");
    Open(false);
    CHECK(g_app->InWizard());
    CHECK(fs::exists(g_dir / "launcher.toml") && !fs::exists(g_dir / "settings.toml"));
    Key(ImGuiKey_Escape);
    CHECK(!g_app->InWizard() && g_app->Page() == PageId::Play);

    SECTION("no component, no page");
    CHECK(!g_app->HasPage(PageId::Optional));
    g_app->Show(PageId::Optional);
    CHECK(g_app->Page() == PageId::Play);

    SECTION("pages by keyboard");
    Key(ImGuiKey_PageDown, ImGuiMod_Ctrl);
    CHECK(g_app->Page() == PageId::Files);
    Key(ImGuiKey_PageUp, ImGuiMod_Ctrl);
    Key(ImGuiKey_PageUp, ImGuiMod_Ctrl);
    CHECK(g_app->Page() == PageId::Updates);
    Key(ImGuiKey_PageUp, ImGuiMod_Ctrl);
    CHECK(g_app->Page() == PageId::Crash);  // no HD extras in between

    SECTION("a setting by keyboard");
    g_app->Show(PageId::Sound);
    AskFocus();
    Frame(4);
    Key(ImGuiKey_Enter);      // opens the list
    Key(ImGuiKey_DownArrow);  // Automatic to Mono
    Key(ImGuiKey_Enter);
    CHECK(Text(g_dir / "settings.toml") == "audio_output = 3\ngraphics_preset = \"automatic\"\n");
    CHECK(Focused());

    SECTION("Escape to the menu, arrows and Enter to another page");
    Key(ImGuiKey_Escape);
    Key(ImGuiKey_DownArrow);
    Key(ImGuiKey_Enter);
    CHECK(g_app->Page() == PageId::System);
    Key(ImGuiKey_Space);
    CHECK(Text(g_dir / "settings.toml").find("pause_on_focus_loss = false") != std::string::npos);

    SECTION("reset asks first");
    Key(ImGuiKey_DownArrow);
    Key(ImGuiKey_DownArrow);  // past the mods
    Key(ImGuiKey_Enter);
    Key(ImGuiKey_Escape);
    CHECK(Text(g_dir / "settings.toml").find("pause_on_focus_loss = false") != std::string::npos);
    Key(ImGuiKey_Enter);
    Key(ImGuiKey_RightArrow);
    Key(ImGuiKey_Enter);
    CHECK(Text(g_dir / "settings.toml") == "audio_output = 3\ngraphics_preset = \"automatic\"\npause_on_focus_loss = true\n");

    SECTION("the slider, by keyboard");
    g_app->Show(PageId::Display);
    AskFocus();
    Frame(4);
    for (int i = 0; i < 3; i++) Key(ImGuiKey_DownArrow);
    Key(ImGuiKey_Enter);
    for (int i = 0; i < 3; i++) Key(ImGuiKey_RightArrow);
    Key(ImGuiKey_Enter);
    CHECK(Text(g_dir / "settings.toml").find("render_percent = 115\n") != std::string::npos);
    CHECK(Text(g_dir / "settings.toml").find("graphics_preset = \"custom\"\n") != std::string::npos);
    g_app->Show(PageId::System);
    Frame(4);

    SECTION("a mouse click in the menu");
    io.AddMousePosEvent(60, 130);  // the first row: 117 to 144 with this font
    Frame(2);
    io.AddMouseButtonEvent(0, true);
    Frame(2);
    io.AddMouseButtonEvent(0, false);
    Frame(2);
    CHECK(g_app->Page() == PageId::Play);
    io.AddMousePosEvent(-1000, -1000);
    Frame(2);

    SECTION("a virtual controller");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    g_pads = std::make_unique<Gamepads>();
    CHECK(g_pads->Start());
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "Test pad";
    SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    CHECK(id != 0);
    SDL_Joystick* joy = SDL_OpenJoystick(id);
    for (int i = 0; i < 50 && !g_pads->Any(); i++) {
        Frame();
        Sleep(5);
    }
    CHECK(g_pads->Any());
    auto press = [&](int b) {
        SDL_SetJoystickVirtualButton(joy, b, true);
        Frame(3);
        SDL_SetJoystickVirtualButton(joy, b, false);
        Frame(3);
    };
    g_app->Show(PageId::System);
    press(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    CHECK(g_app->Page() == PageId::Textures);
    press(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
    press(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
    CHECK(g_app->Page() == PageId::Sound && Focused());
    press(SDL_GAMEPAD_BUTTON_SOUTH);
    press(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    press(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(Text(g_dir / "settings.toml").find("audio_output = 1\n") != std::string::npos);
    press(SDL_GAMEPAD_BUTTON_EAST);  // to the menu
    press(SDL_GAMEPAD_BUTTON_DPAD_UP);
    press(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(g_app->Page() == PageId::Graphics);
    Settle();
    // the wizard, only with the controller: into a folder and out again
    g_app->OpenWizard();
    Frame(4);
    press(SDL_GAMEPAD_BUTTON_EAST);
    CHECK(!g_app->InWizard());
    SDL_CloseJoystick(joy);
    SDL_DetachVirtualJoystick(id);
    for (int i = 0; i < 50 && g_pads->Any(); i++) {
        Frame();
        Sleep(5);
    }
    int left = 0;  // this PC's own controllers stay
    SDL_free(SDL_GetGamepads(&left));
    CHECK(g_pads->Any() == (left > 0));
    std::printf("  %d other controllers on this PC\n", left);

    SECTION("a dropped file is checked");
    g_app->Dropped(g_dir / "AlterEcho.exe");
    Settle();
    CHECK(g_app->InWizard());
    Key(ImGuiKey_Escape);
    Key(ImGuiKey_Escape);
    CHECK(!g_app->InWizard());

    SECTION("a component's page: install and remove");
    Open(true);
    Key(ImGuiKey_Escape);
    CHECK(g_app->HasPage(PageId::Optional));
    g_app->Show(PageId::Optional);
    AskFocus();
    Frame(4);
    Key(ImGuiKey_Enter);
    CHECK(g_app->Working());
    Settle();
    CHECK(fs::exists(g_dir / "extra"));
    AskFocus();
    Frame(4);
    Key(ImGuiKey_Enter);
    Settle();
    CHECK(!fs::exists(g_dir / "extra"));

    SECTION("the renderer page, by keyboard");
    using renderers::Id;
    std::string error;
    for (Id id : renderers::kAll) {
        std::string key = renderers::Key(id);
        fs::create_directories(g_dir / "renderer_store" / key);
        CHECK(WriteFileAtomic(g_dir / "renderer_store" / key / ("AlterEcho_" + key + ".dll"), key, error));
    }
    g_app->AskRenderer();
    Settle();
    CHECK(g_app->AtRenderer() && Focused());
    Key(ImGuiKey_Escape);
    CHECK(!g_app->InWizard() && !fs::exists(g_dir / "renderers"));
    g_app->AskRenderer();
    Settle();
    CHECK(Focused());
    // the recommended one is chosen; past DirectX 11, the greyed Vulkan and the option to the button
    for (int i = 0; i < 3; i++) Key(ImGuiKey_DownArrow);
    Key(ImGuiKey_Enter);
    Settle();
    CHECK(!g_app->InWizard() && Installed(Id::D3D12) && !Installed(Id::D3D11) && !Installed(Id::Vulkan));
    CHECK(Text(g_dir / "settings.toml").find("renderer = \"d3d12\"\n") != std::string::npos);
    // another in its place, with the first kept as an extra: its box is shown when the option is on
    g_app->AskRenderer();
    Settle();
    Key(ImGuiKey_DownArrow);  // DirectX 11
    Key(ImGuiKey_Enter);
    Key(ImGuiKey_DownArrow);  // the option
    Key(ImGuiKey_Space);
    Key(ImGuiKey_DownArrow);  // DirectX 12 as an extra
    Key(ImGuiKey_Space);
    Key(ImGuiKey_DownArrow);  // Install
    Key(ImGuiKey_Enter);
    Settle();
    CHECK(!g_app->InWizard() && Installed(Id::D3D12) && Installed(Id::D3D11) && !Installed(Id::Vulkan));
    CHECK(Text(g_dir / "settings.toml").find("renderer = \"d3d11\"\n") != std::string::npos);
    CHECK(Text(g_dir / "renderers" / "default.txt") == "d3d11\n");
    // the preset row: Custom since the slider, up and Enter takes the last one; then the button for the recommended ones
    g_app->Show(PageId::Graphics);
    AskFocus();
    Frame(4);
    auto preset = [&](const char* key) { return Text(g_dir / "settings.toml").find(std::string("graphics_preset = \"") + key + "\"\n") != std::string::npos; };
    Key(ImGuiKey_Enter);
    Key(ImGuiKey_DownArrow);
    Key(ImGuiKey_Enter);
    CHECK(preset("automatic") || preset("low"));
    Key(ImGuiKey_Enter);
    Key(ImGuiKey_DownArrow);
    Key(ImGuiKey_DownArrow);
    Key(ImGuiKey_Enter);
    CHECK(!preset("automatic") && !preset("custom"));
    Key(ImGuiKey_DownArrow);
    Key(ImGuiKey_Enter);
    CHECK(preset("automatic"));
    // the button is gone with it: the renderer is the next row
    AskFocus();
    Frame(4);
    Key(ImGuiKey_DownArrow);
    Key(ImGuiKey_Enter);
    Key(ImGuiKey_UpArrow);
    Key(ImGuiKey_Enter);
    CHECK(Text(g_dir / "settings.toml").find("renderer = \"d3d12\"\n") != std::string::npos);

    SECTION("the renderer page, by controller");
    SDL_JoystickID id2 = SDL_AttachVirtualJoystick(&desc);
    joy = SDL_OpenJoystick(id2);
    for (int i = 0; i < 20; i++) {
        Frame();
        Sleep(5);
    }
    Key(ImGuiKey_DownArrow);  // to the button under the list
    press(SDL_GAMEPAD_BUTTON_SOUTH);
    Settle();
    CHECK(g_app->AtRenderer() && Focused());
    press(SDL_GAMEPAD_BUTTON_EAST);
    CHECK(!g_app->InWizard());
    g_app->AskRenderer();
    Settle();
    // Vulkan does not run on the made-up PC, so down goes from DirectX 11 to the option; off again, one renderer stays
    press(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    press(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    press(SDL_GAMEPAD_BUTTON_SOUTH);
    press(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    press(SDL_GAMEPAD_BUTTON_SOUTH);
    Settle();
    CHECK(!g_app->InWizard() && Installed(Id::D3D12) && !Installed(Id::D3D11));
    SDL_CloseJoystick(joy);
    SDL_DetachVirtualJoystick(id2);

    SECTION("every page draws, also small and at 200%");
    for (float scale : {1.0f, 2.0f}) {
        ApplyStyle(scale);
        io.DisplaySize = {820 * scale, 560 * scale};
        for (int p = 0; p <= int(PageId::Updates); p++) {
            g_app->Show(PageId(p));
            Settle();
            CHECK(g_app->Page() == PageId(p));
        }
        g_app->AskRenderer();
        Settle();
        CHECK(g_app->AtRenderer());
        Key(ImGuiKey_Escape);
    }

    g_app.reset();
    g_pads.reset();
    ImGui::DestroyContext();
    return Finish();
}
