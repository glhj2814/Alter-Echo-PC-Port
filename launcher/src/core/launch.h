#pragma once
#include <string>

#include "core/settings.h"
#include "core/util.h"

// Starting the game: AlterEcho.exe [--mute] [...] [--game <the game's own options>] (src/game/launch_args.cpp)
namespace ae::launch {

inline constexpr wchar_t kGameExe[] = L"AlterEcho.exe";

// the command line after the EXE's name; error names what is wrong with the player's own words
bool Arguments(const LauncherConfig& c, std::wstring& line, std::string& error);

// is the recompiled code there, or does the next start have to build it (sdk/runtime/app/game_code.cpp)
enum class Code { Ready, BuildsAtStart, CannotBuild };
Code CodeState(const fs::path& exe_dir, const std::string& xbe_sha1);

bool Running(const fs::path& exe_dir);  // any AlterEcho.exe of this folder; the game restarts itself between parts

class Game {
public:
    ~Game();
    bool Start(const fs::path& exe_dir, const LauncherConfig& c, std::string& error);
    // once the process ended; code is how
    bool Ended(uint32_t& code);

private:
    void* process_ = nullptr;
};

}  // namespace ae::launch
