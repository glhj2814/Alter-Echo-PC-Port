// before the game starts: the chosen renderer is one of the installed ones
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdlib>
#include <string>

#include "app/app.h"
#include "core/log.h"
#include "gpu/backend.h"

namespace app {

namespace {

// XBE_NO_MESSAGES, for tests: the text only goes to the log
int Tell(const std::wstring& text, UINT type) {
    LOGE("Message: %ls", text.c_str());
    if (std::getenv("XBE_NO_MESSAGES")) return IDCANCEL;
    return MessageBoxW(nullptr, text.c_str(), kGame.short_title, type | MB_TOPMOST | MB_SETFOREGROUND);
}

std::wstring Name(Renderer r) {
    std::string name = RendererName(r);
    if (name.starts_with("Direct3D")) name.replace(0, 8, "DirectX");  // as the launcher and the menus say
    return std::wstring(name.begin(), name.end());
}

bool HasLauncher() {
    std::error_code ec;
    return kGame.launcher && std::filesystem::exists(ExeDir() / kGame.launcher, ec);
}

void OpenLauncher() {
    std::wstring exe = (ExeDir() / kGame.launcher).wstring();
    std::wstring line = L"\"" + exe + L"\" --page graphics";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, ExeDir().c_str(), &si, &pi)) return;
    AllowSetForegroundWindow(pi.dwProcessId);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

}  // namespace

bool CheckRenderer() {
    Settings& s = Get();
    gpu::RendererState state = gpu::InstalledRenderer(s.renderer);
    if (state == gpu::RendererState::Ready) return true;
    std::wstring what = Name(s.renderer) + (state == gpu::RendererState::Missing
                                                ? L" is the chosen renderer, but it is not installed."
                                                : L" is the chosen renderer, but its files are damaged or from another version.");
    Renderer other = gpu::Renderer(s.renderer);
    if (other != s.renderer) {
        what += L"\n\nThe game uses " + Name(other) + L" instead.";
        if (HasLauncher()) what += L" The launcher can install " + Name(s.renderer) + L" again, on its Graphics page.";
        s.renderer = other;
        Save();
        Tell(what, MB_OK | MB_ICONINFORMATION);
        return true;
    }
    if (state == gpu::RendererState::Missing) what = L"No renderer is installed for the game yet.";
    if (!HasLauncher()) {
        Tell(what + L"\n\nThe game needs one to draw its picture. Install the game again.", MB_OK | MB_ICONERROR);
        return false;
    }
    what += L"\n\nThe game needs one to draw its picture. Open the launcher to choose one?";
    if (Tell(what, MB_OKCANCEL | MB_ICONERROR) == IDOK) OpenLauncher();
    return false;
}

}  // namespace app
