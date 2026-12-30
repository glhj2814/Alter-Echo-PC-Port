#include "core/crash.h"

#include <windows.h>

#include <algorithm>

#include "core/json.h"
#include "core/settings.h"

namespace ae::crash {

namespace {

fs::path Script(const fs::path& exe_dir) { return exe_dir / "tools" / "push_crash_logs.ps1"; }

bool RunScript(const fs::path& exe_dir, const std::wstring& args, std::string& text) {
    wchar_t system[MAX_PATH];
    GetSystemDirectoryW(system, MAX_PATH);
    fs::path shell = fs::path(system) / "WindowsPowerShell" / "v1.0" / "powershell.exe";
    RunResult r;
    // as the game starts it (src/common/crash_logger.cpp)
    std::wstring line = L"-NoProfile -NonInteractive -ExecutionPolicy RemoteSigned -File " + QuoteArg(Script(exe_dir).wstring()) + L" " + args;
    if (!Run(shell, line, exe_dir, r, 30000)) {
        text = "PowerShell did not start.";
        return false;
    }
    text = r.output;
    while (!text.empty() && uint8_t(text.back()) <= ' ') text.pop_back();
    return r.code == 0;
}

}  // namespace

State Read(const fs::path& exe_dir) {
    State s;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(exe_dir / "CrashLogs", ec)) {
        std::string name = Utf8(e.path().filename());
        if (name.starts_with("crash_") && name.ends_with(".txt") && e.is_regular_file(ec)) s.reports.push_back(name);
    }
    std::sort(s.reports.rbegin(), s.reports.rend());
    s.script = fs::exists(Script(exe_dir), ec);
    std::string text;
    s.on = fs::exists(exe_dir / "crash_upload.json", ec);
    json::Value v;
    if (s.on && ReadFile(exe_dir / "crash_upload.json", text) && json::Parse(text, v)) s.repo = v["repo"].Text();
    return s;
}

bool Enable(const fs::path& exe_dir, const std::string& repo, std::string& message) {
    if (!ValidRepo(repo)) {
        message = "Type the repository as owner/name first.";
        return false;
    }
    return RunScript(exe_dir, L"-Enable -Repo " + Wide(repo), message);
}

bool Disable(const fs::path& exe_dir, std::string& message) { return RunScript(exe_dir, L"-Disable", message); }

bool Preview(const fs::path& exe_dir, std::string& text) { return RunScript(exe_dir, L"-Preview", text); }

}  // namespace ae::crash
