#include "core/launch.h"

#include <windows.h>
#include <tlhelp32.h>

#include <fstream>
#include <sstream>

namespace ae::launch {

namespace {

// words of the player's own, passed on as they are
bool AddWords(const std::string& text, size_t limit, std::wstring& line, std::string& error) {
    std::istringstream words(text);
    for (std::string word; words >> word;) {
        for (char c : word)
            if (uint8_t(c) < 0x21 || uint8_t(c) > 0x7E || c == '"') {
                error = "The start option " + word + " has characters that cannot be used.";
                return false;
            }
        if (word.size() >= limit) {
            error = "The start option " + word + " is too long.";
            return false;
        }
        line += L" " + Wide(word);
    }
    return true;
}

}  // namespace

bool Arguments(const LauncherConfig& c, std::wstring& line, std::string& error) {
    line.clear();
    if (c.mute) line += L" --mute";
    if (!AddWords(c.exe_args, 1000, line, error)) return false;
    std::wstring game;
    if (c.skip_movies) game += L" -nomovies";
    if (c.widescreen) game += L" -16x9";
    if (!AddWords(c.game_args, 63, game, error)) return false;  // the game's own limit
    if (c.level.find_first_of(" \t-") != std::string::npos) {
        error = "The level name " + c.level + " is not one of the game's.";
        return false;
    }
    if (!AddWords(c.level, 63, game, error)) return false;
    if (!game.empty()) line += L" --game" + game;
    if (!line.empty()) line.erase(0, 1);
    return true;
}

Code CodeState(const fs::path& exe_dir, const std::string& xbe_sha1) {
    fs::path exe = exe_dir / kGameExe, dll = exe_dir / L"AlterEcho.dll";
    std::error_code ec;
    WIN32_FILE_ATTRIBUTE_DATA a{};
    auto built = fs::last_write_time(dll, ec);
    if (!ec && GetFileAttributesExW(exe.c_str(), GetFileExInfoStandard, &a)) {
        std::ifstream stamp(exe_dir / L"AlterEcho_built.txt");
        if (!stamp) {
            if (built > fs::last_write_time(exe, ec)) return Code::Ready;
        } else {
            uint64_t size = (uint64_t(a.nFileSizeHigh) << 32) | a.nFileSizeLow;
            uint64_t time = (uint64_t(a.ftLastWriteTime.dwHighDateTime) << 32) | a.ftLastWriteTime.dwLowDateTime;
            std::string line;
            if (std::getline(stamp, line) && line == std::to_string(size) + " " + std::to_string(time) + " " + xbe_sha1)
                return Code::Ready;
        }
    }
    bool compiler = fs::exists(exe_dir / "compiler" / "xbe_recomp.exe", ec) && fs::exists(exe_dir / "compiler" / "clang.exe", ec) &&
                    fs::exists(exe_dir / "compiler" / "lld-link.exe", ec);
    return compiler ? Code::BuildsAtStart : Code::CannotBuild;
}

bool Running(const fs::path& exe_dir) {
    HANDLE list = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (list == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W e{sizeof(e)};
    bool found = false;
    for (BOOL more = Process32FirstW(list, &e); more && !found; more = Process32NextW(list, &e)) {
        if (_wcsicmp(e.szExeFile, kGameExe) != 0) continue;
        HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID);
        if (!p) continue;
        wchar_t path[2048];
        DWORD n = 2048;
        std::error_code ec;
        if (QueryFullProcessImageNameW(p, 0, path, &n)) found = fs::equivalent(path, exe_dir / kGameExe, ec) && !ec;
        CloseHandle(p);
    }
    CloseHandle(list);
    return found;
}

Game::~Game() {
    if (process_) CloseHandle(process_);
}

bool Game::Start(const fs::path& exe_dir, const LauncherConfig& c, std::string& error) {
    std::wstring args;
    if (!Arguments(c, args, error)) return false;
    fs::path exe = exe_dir / kGameExe;
    std::wstring line = L"\"" + exe.wstring() + L"\"" + (args.empty() ? L"" : L" " + args);
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, exe_dir.c_str(), &si, &pi)) {
        error = "AlterEcho.exe did not start: " + LastErrorText(GetLastError());
        return false;
    }
    AllowSetForegroundWindow(pi.dwProcessId);
    CloseHandle(pi.hThread);
    if (process_) CloseHandle(process_);
    process_ = pi.hProcess;
    return true;
}

bool Game::Ended(uint32_t& code) {
    if (!process_ || WaitForSingleObject(process_, 0) != WAIT_OBJECT_0) return false;
    DWORD c = 0;
    GetExitCodeProcess(process_, &c);
    code = c;
    CloseHandle(process_);
    process_ = nullptr;
    return true;
}

}  // namespace ae::launch
