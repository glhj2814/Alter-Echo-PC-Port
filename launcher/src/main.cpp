// The launcher's window: one for each port folder, drawn with Direct3D 11 (WARP where there is no graphics card).
//   AlterEchoLauncher.exe [--page name] [--offscreen]
// --offscreen opens it beyond the screens without taking the focus, for tests. --page renderer asks for the renderer.
// With --probe it is one of the processes that ask the graphics drivers for core/pc_check.cpp, without a window.
#include <windows.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <mmsystem.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <memory>

#include <imgui.h>
#include <backends/imgui_impl_dx11.h>
#include <backends/imgui_impl_win32.h>

#include "core/game_icon.h"
#include "core/game_look.h"
#include "ui/app.h"
#include "ui/gamepad.h"
#include "ui/widgets.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

using Microsoft::WRL::ComPtr;

namespace {

HWND g_hwnd = nullptr;
ComPtr<ID3D11Device> g_device;
ComPtr<ID3D11DeviceContext> g_context;
ComPtr<IDXGISwapChain> g_swap;
ComPtr<ID3D11RenderTargetView> g_target;
std::unique_ptr<ae::ui::App> g_app;
UINT g_dpi = 96;
bool g_new_dpi = false;
UINT g_width = 0, g_height = 0;  // a size to change to
bool g_offscreen = false;
bool g_hardware = false;         // a graphics card draws the window
int g_awake = 10;                // frames still drawn without input

bool CreateDevice() {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = g_hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    for (D3D_DRIVER_TYPE type : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP})
        if (SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr, type, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &sd, &g_swap, &g_device,
                                                    nullptr, &g_context))) {
            g_hardware = type == D3D_DRIVER_TYPE_HARDWARE;
            return true;
        }
    return false;
}

void MakeTarget() {
    ComPtr<ID3D11Texture2D> back;
    if (SUCCEEDED(g_swap->GetBuffer(0, IID_PPV_ARGS(&back)))) g_device->CreateRenderTargetView(back.Get(), nullptr, &g_target);
}

ae::icon::Maker g_icon;
ae::look::Look g_look;    // the game's own, empty until its files are found
ae::fs::path g_look_from;

std::vector<ComPtr<ID3D11ShaderResourceView>> g_art;  // the game's menu pictures

ae::ui::Art Upload(const ae::look::Picture& p) {
    if (p.width <= 0 || p.height <= 0) return {};
    D3D11_TEXTURE2D_DESC d{UINT(p.width), UINT(p.height), 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
    D3D11_SUBRESOURCE_DATA data{p.px.data(), UINT(p.width) * 4, 0};
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> view;
    if (FAILED(g_device->CreateTexture2D(&d, &data, &texture)) || FAILED(g_device->CreateShaderResourceView(texture.Get(), nullptr, &view))) return {};
    g_art.push_back(view);
    return {ImTextureID(view.Get()), float(p.width), float(p.height)};
}

void UploadMenu() {
    ae::ui::Theme& t = ae::ui::GetTheme();
    const ae::look::Menu& m = g_look.menu;
    g_art.clear();
    for (auto [to, from] : {std::pair{&t.back, &m.back}, {&t.flames, &m.flames}, {&t.name, &m.name}, {&t.streak, &m.streak}, {&t.outline, &m.outline},
                            {&t.bar, &m.bar}, {&t.knob, &m.knob}})
        *to = Upload(*from);
}

// only for the player at the window: never in tests, behind other windows or when switched off
void MenuSound(bool choose) {
    const std::string& wav = choose ? g_look.menu.choose : g_look.menu.move;
    if (g_offscreen || wav.empty() || GetForegroundWindow() != g_hwnd || !g_app || !g_app->Config().sounds) return;
    PlaySoundA(wav.data(), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

// Arial for texts to read, which the game has too, at the size of the screen the window is on. Everything else takes the
// letters of the game's menu font, once the game is found.
void LoadFonts() {
    float scale = float(g_dpi) / 96.0f;
    ae::ui::ApplyStyle(scale);
    ImFontAtlas& atlas = *ImGui::GetIO().Fonts;
    atlas.Clear();
    char windows[MAX_PATH];
    GetWindowsDirectoryA(windows, MAX_PATH);
    static const ImWchar ranges[] = {0x20, 0x24F, 0x370, 0x3FF, 0x400, 0x52F, 0x2010, 0x2026, 0};
    auto add = [&](const char* file, float size) -> ImFont* {
        std::string path = std::string(windows) + "\\Fonts\\" + file;
        if (GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
            ImFontConfig c;
            c.SizePixels = std::round(size * scale);
            return atlas.AddFontDefault(&c);
        }
        return atlas.AddFontFromFileTTF(path.c_str(), std::round(size * scale), nullptr, ranges);
    };
    ae::ui::Theme& t = ae::ui::GetTheme();
    t.body = add("arial.ttf", 18);
    t.small_ = add("arial.ttf", 15.5f);
    t.title = add("seguisb.ttf", 34);
    t.menu = add("segoeui.ttf", 20);
    t.control = add("segoeui.ttf", 18);

    struct Placed {
        int rect;
        ImFont* font;
        float size;  // of the game's
        const ae::look::Glyph* glyph;
    };
    std::vector<Placed> placed;
    for (auto [font, size] : {std::pair{t.title, 0.95f}, std::pair{t.menu, 0.5f}, std::pair{t.control, 0.44f}})
        for (const ae::look::Glyph& g : g_look.font.glyphs) {
            float s = size * scale;
            // a clear pixel all round: ImGui packs these side by side, and letters fall between the screen's pixels
            int w = std::max(1, int(std::ceil(g.w * s))) + 2, h = std::max(1, int(std::ceil(g.h * s))) + 2;
            placed.push_back({atlas.AddCustomRectFontGlyph(font, g.code, w, h, (g.before + g.width + g.after) * s), font, s, &g});
        }
    int hints[std::size(t.hints)];
    const int hint_h = int(ae::ui::Px(22));
    for (size_t i = 0; i < std::size(t.hints); i++)
        hints[i] = atlas.AddCustomRectRegular(std::max(1, int(std::round(float(hint_h) * ae::ui::HintShape(ae::ui::Hint(i))))), hint_h);
    atlas.Build();

    unsigned char* alpha = nullptr;
    int tw = 0, th = 0;
    atlas.GetTexDataAsAlpha8(&alpha, &tw, &th);
    for (const Placed& p : placed) {
        const ImFontAtlasCustomRect& r = *atlas.GetCustomRectByIndex(p.rect);
        ae::look::Picture from{p.glyph->w, p.glyph->h, {}};
        for (uint8_t a : p.glyph->alpha) from.px.push_back(uint32_t(a) << 24);
        ae::look::Picture to = ae::look::Resize(from, r.Width - 2, r.Height - 2);
        for (int y = 0; y < to.height; y++)
            for (int x = 0; x < to.width; x++) alpha[(r.Y + 1 + y) * tw + r.X + 1 + x] = uint8_t(to.px[size_t(y) * to.width + x] >> 24);
        // on the line of Windows' letters, which fill in for the ones the game lacks
        if (auto* g = const_cast<ImFontGlyph*>(p.font->FindGlyphNoFallback(p.glyph->code))) {
            float x = std::round(p.glyph->before * p.size) - 1, y = std::round(p.font->Ascent + (p.glyph->top - g_look.font.baseline) * p.size) - 1;
            g->X1 += x - g->X0;
            g->X0 = x;
            g->Y1 += y - g->Y0;
            g->Y0 = y;
        }
    }
    unsigned char* rgba = nullptr;
    atlas.GetTexDataAsRGBA32(&rgba, &tw, &th);
    for (size_t i = 0; i < std::size(t.hints); i++) {
        const ImFontAtlasCustomRect& r = *atlas.GetCustomRectByIndex(hints[i]);
        std::vector<uint32_t> px = ae::ui::HintPicture(ae::ui::Hint(i), r.Width, r.Height);
        for (int y = 0; y < r.Height; y++) memcpy(rgba + (size_t(r.Y + y) * tw + r.X) * 4, &px[size_t(y) * r.Width], size_t(r.Width) * 4);
        t.hints[i].w = float(r.Width);
        t.hints[i].h = float(r.Height);
        atlas.CalcCustomRectUV(&r, &t.hints[i].uv0, &t.hints[i].uv1);
    }
    ImGui_ImplDX11_InvalidateDeviceObjects();
}

void ShowIcon(const std::string& ico) {
    for (auto [kind, metric] : {std::pair{ICON_BIG, SM_CXICON}, std::pair{ICON_SMALL, SM_CXSMICON}}) {
        // the last one stays in memory: the window may still show it
        if (void* icon = ae::icon::Handle(ico, GetSystemMetricsForDpi(metric, g_dpi))) SendMessageW(g_hwnd, WM_SETICON, WPARAM(kind), LPARAM(icon));
    }
}

// the game's files were found, or are others now
void TakeLook() {
    const ae::source::Check& game = g_app->Game();
    ae::fs::path from = game.verdict == ae::source::Verdict::Good ? game.path : ae::fs::path();
    if (from == g_look_from) return;
    g_look_from = from;
    std::string error;
    g_look = {};
    if (!from.empty() && ae::look::Read(game, g_look, error) && !g_icon.Settled()) ShowIcon(ae::icon::File(ae::icon::Plain(g_look), true));
    UploadMenu();
    g_new_dpi = true;  // the fonts are made again
}

// the desktop icon, made once the game has been built; also asked while the launcher is minimized for the game
void TakeIcon() {
    std::string ico;
    if (g_icon.Poll(g_app->Game(), ae::ExeDir()) && ae::ReadFile(ae::ExeDir() / ae::look::kIconFile, ico)) ShowIcon(ico);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    g_awake = std::max(g_awake, 10);
    if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return 1;
    switch (msg) {
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) {
                g_width = LOWORD(lp);
                g_height = HIWORD(lp);
            }
            return 0;
        case WM_GETMINMAXINFO: {
            auto* info = reinterpret_cast<MINMAXINFO*>(lp);
            info->ptMinTrackSize = {MulDiv(820, int(g_dpi), 96), MulDiv(560, int(g_dpi), 96)};
            return 0;
        }
        case WM_DPICHANGED: {
            g_dpi = HIWORD(wp);
            g_new_dpi = true;
            auto* r = reinterpret_cast<RECT*>(lp);
            SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_DROPFILES: {
            wchar_t path[2048];
            if (g_app && DragQueryFileW(HDROP(wp), 0, path, 2048)) g_app->Dropped(path);
            DragFinish(HDROP(wp));
            SetForegroundWindow(hwnd);
            return 0;
        }
        case WM_SYSCOMMAND:
            if ((wp & 0xFFF0) == SC_KEYMENU) return 0;  // Alt would open the empty window menu
            break;
        case WM_CLOSE:
            if (g_app && g_app->Working() &&
                MessageBoxW(hwnd, L"Something is still being copied or installed. Stop it and close the launcher?", L"Alter Echo Launcher",
                            MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
                return 0;
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

ae::fs::path Pick(bool folder) {
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return {};
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_DONTADDTORECENT | (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
    const COMDLG_FILTERSPEC types[] = {{L"Xbox disc image or default.xbe", L"*.iso;default.xbe"}, {L"All files", L"*.*"}};
    if (!folder) dialog->SetFileTypes(2, types);
    dialog->SetTitle(folder ? L"The folder with default.xbe" : L"Your copy of Alter Echo");
    ComPtr<IShellItem> item;
    wchar_t* path = nullptr;
    if (FAILED(dialog->Show(g_hwnd)) || FAILED(dialog->GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) return {};
    ae::fs::path p = path;
    CoTaskMemFree(path);
    return p;
}

void Restart(const ae::fs::path& exe) {
    std::wstring line = L"\"" + exe.wstring() + L"\" --page updates --after-update " + std::to_wstring(GetCurrentProcessId()) + (g_offscreen ? L" --offscreen" : L"");
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, exe.parent_path().c_str(), &si, &pi)) return;
    AllowSetForegroundWindow(pi.dwProcessId);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
}

void Render() {
    if (g_width && g_height) {
        g_target.Reset();
        g_swap->ResizeBuffers(0, g_width, g_height, DXGI_FORMAT_UNKNOWN, 0);
        g_width = g_height = 0;
        MakeTarget();
    }
    TakeLook();
    if (g_new_dpi) {
        g_new_dpi = false;
        LoadFonts();
    }
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    for (ae::ui::Art& a : ae::ui::GetTheme().hints) a.id = ImGui::GetIO().Fonts->TexID;
    g_app->Frame();
    ImGui::Render();
    const float back[] = {ae::ui::color::kBack.x, ae::ui::color::kBack.y, ae::ui::color::kBack.z, 1};
    g_context->OMSetRenderTargets(1, g_target.GetAddressOf(), nullptr);
    if (g_target) g_context->ClearRenderTargetView(g_target.Get(), back);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    g_swap->Present(1, 0);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    bool& offscreen = g_offscreen;
    ae::ui::PageId page = ae::ui::PageId::Play;
    bool ask_renderer = false;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc == 3 && !wcscmp(argv[1], L"--probe")) return ae::pc::Probe(argv[2]);
    for (int i = 1; i < argc; i++) {
        std::wstring a = argv[i];
        if (a == L"--offscreen") offscreen = true;
        if (a == L"--page" && i + 1 < argc) {
            std::string word = ae::Utf8(std::wstring_view(argv[++i]));
            ask_renderer = word == "renderer";
            ae::ui::App::PageNamed(ask_renderer ? "graphics" : word, page);
        }
        if (a == L"--after-update" && i + 1 < argc) {
            // the launcher this one replaces, whose file goes away once it has ended
            if (HANDLE old = OpenProcess(SYNCHRONIZE, FALSE, DWORD(_wtoi(argv[++i])))) {
                WaitForSingleObject(old, 15000);
                CloseHandle(old);
            }
        }
    }
    LocalFree(argv);

    // one launcher for each folder: a second start brings the first to the front
    ae::fs::path dir = ae::ExeDir();
    std::string folder = ae::Lower(ae::Utf8(dir));
    std::wstring name = L"AlterEchoLauncher-" + ae::Wide(ae::Sha1(folder.data(), folder.size()));
    HANDLE only = CreateMutexW(nullptr, FALSE, name.c_str());
    if (only && GetLastError() == ERROR_ALREADY_EXISTS) {
        for (int i = 0; i < 50; i++) {  // it may still be opening its window
            if (HWND first = FindWindowW(name.c_str(), nullptr)) {
                if (IsIconic(first)) ShowWindow(first, SW_RESTORE);
                SetForegroundWindow(first);
                break;
            }
            Sleep(100);
        }
        return 0;
    }
    (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    ae::update::CleanUp(dir);
    ae::renderers::CleanUp(dir);

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpszClassName = name.c_str();
    RegisterClassExW(&wc);
    POINT at{0, 0};
    if (!offscreen) GetCursorPos(&at);
    MONITORINFO mi{sizeof(mi)};
    HMONITOR monitor = MonitorFromPoint(at, MONITOR_DEFAULTTOPRIMARY);
    GetMonitorInfoW(monitor, &mi);
    // made hidden on that monitor first, so Windows gives it that monitor's DPI
    g_hwnd = CreateWindowExW(offscreen ? WS_EX_NOACTIVATE : 0, name.c_str(), L"Alter Echo Launcher", WS_OVERLAPPEDWINDOW, mi.rcWork.left,
                             mi.rcWork.top, 640, 480, nullptr, nullptr, inst, nullptr);
    g_dpi = GetDpiForWindow(g_hwnd);
    RECT r{0, 0, MulDiv(1060, int(g_dpi), 96), MulDiv(720, int(g_dpi), 96)};
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, g_dpi);
    int w = std::min(r.right - r.left, mi.rcWork.right - mi.rcWork.left), h = std::min(r.bottom - r.top, mi.rcWork.bottom - mi.rcWork.top);
    int x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - w) / 2, y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - h) / 2;
    if (offscreen) x = -20000, y = 0;
    SetWindowPos(g_hwnd, offscreen ? HWND_BOTTOM : nullptr, x, y, w, h, SWP_NOACTIVATE | (offscreen ? 0u : UINT(SWP_NOZORDER)));
    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    if (!CreateDevice()) {
        MessageBoxW(nullptr, L"The launcher needs Direct3D 11, which did not start. The game itself can still be started with AlterEcho.exe.",
                    L"Alter Echo Launcher", MB_ICONERROR);
        return 1;
    }
    MakeTarget();

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_device.Get(), g_context.Get());
    LoadFonts();

    ae::ui::Gamepads pads;
    pads.Start();
    ae::ui::Host host;
    host.minimize = [] { ShowWindow(g_hwnd, SW_MINIMIZE); };
    host.restore = [] {
        if (IsIconic(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
    };
    host.quit = [] { PostMessageW(g_hwnd, WM_CLOSE, 0, 0); };
    host.pick = Pick;
    ae::ui::GetTheme().sound = MenuSound;
    host.shortcut_ready = [] { return g_icon.Settled(); };
    host.shortcut = [dir](std::string& error) { return ae::look::MakeShortcut(ae::look::DesktopFolder(), dir, error); };
    host.restart = Restart;
    host.check_pc = [] {
        wchar_t exe[2048];
        GetModuleFileNameW(nullptr, exe, 2048);
        return ae::pc::Check(ae::pc::AskWith(exe));
    };
    g_app = std::make_unique<ae::ui::App>(dir, host, ae::MakeComponents(dir));
    g_app->Show(page);
    if (ask_renderer) g_app->AskRenderer();
    // tests show no window and stay off the net, but for the one with a server on this PC
    if (!offscreen || GetEnvironmentVariableW(L"ALTERECHO_TEST_UPDATE", nullptr, 0)) g_app->AutoUpdate();
    DragAcceptFiles(g_hwnd, TRUE);
    ShowWindow(g_hwnd, offscreen ? SW_SHOWNOACTIVATE : SW_SHOWNORMAL);

    for (bool run = true; run;) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) run = false;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!run) break;
        TakeIcon();
        bool front = GetForegroundWindow() == g_hwnd;
        pads.Update(front);
        // an idle launcher takes next to no time: it draws on input, while something moves, and now and then
        bool lively = g_awake > 0 || g_app->Animating() || (front && (pads.Any() || io.WantTextInput));
        // the fire behind the menu moves at 60 frames a second while the launcher is in front and Windows' animations are on
        BOOL animations = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
        ae::ui::Theme& theme = ae::ui::GetTheme();
        theme.moving = animations && g_hardware && (front || offscreen);
        theme.playstation = pads.PlayStation();
        if (theme.moving && g_awake <= 0 && !IsIconic(g_hwnd)) {
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 14, QS_ALLINPUT);
            lively = true;
        }
        if (g_awake > 0) g_awake--;
        if (!lively || IsIconic(g_hwnd)) MsgWaitForMultipleObjects(0, nullptr, FALSE, 250, QS_ALLINPUT);
        if (IsIconic(g_hwnd)) {
            // still watches the game, but draws nothing
            ImGui_ImplDX11_NewFrame();
            ImGui_ImplWin32_NewFrame();
            ImGui::NewFrame();
            g_app->Frame();
            ImGui::EndFrame();
            continue;
        }
        Render();
    }
    // Checks that only read may still run for seconds. Waiting for them would keep the single-instance lock, and a launcher
    // opened again at once would not show. A copy or an install is waited for, so it can undo what it began.
    if (!g_app->Working()) {
        CloseHandle(only);  // first: Windows can take seconds to end a process a driver still holds
        TerminateProcess(GetCurrentProcess(), 0);
    }
    g_app.reset();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    CoUninitialize();
    return 0;
}
