#pragma once
#include <atomic>
#include <string>
#include <vector>

#include "core/util.h"

// The player's own copy of the game: checking it, and telling the game where it is. The game looks in the folder
// "assets" beside its EXE or in a folder above it, for default.xbe with its folders beside it, else for .iso files
// (sdk/runtime/app/game_files.cpp).
namespace ae::source {

inline constexpr char kXbeSha256[] = "22d264d3efa59ddfbbbe81bd2981953251616ab481065576cb20b7a2b2aec4ae";
inline constexpr uint32_t kTitleId = 0x5451000F;

enum class Verdict {
    Good,
    Missing,           // no such file or folder
    Unreadable,
    NotAnImage,        // a file that is no Xbox disc image
    Damaged,           // cut short or broken
    NoGame,            // no default.xbe
    OtherGame,
    OtherVersion,      // Alter Echo, but not the release this port was made from
    Incomplete,        // the right default.xbe without the game's folders
};
struct Check {
    Verdict verdict = Verdict::Missing;
    std::string message;  // for the player
    fs::path path;        // what was checked: the .iso, or the folder with default.xbe
    bool iso = false;
    uint64_t bytes = 0;   // on disk
    std::string sha256;   // of default.xbe
    std::string xbe_sha1;
    uint32_t title_id = 0;
    std::string title;
    std::vector<std::string> levels;
};
Check Examine(const fs::path& path);  // a folder or an .iso; reads only

struct XbeInfo {
    uint32_t title_id = 0;
    std::string title;
};
bool ReadXbe(const std::string& data, XbeInfo& info);

// where the game would find its files now
fs::path FindAssets(const fs::path& exe_dir);  // empty when there is none
Check Current(const fs::path& exe_dir);        // Missing when there is no assets folder or nothing in it

struct Progress {
    std::atomic<uint64_t> done{0};
    std::atomic<uint64_t> total{0};
    std::atomic<bool> cancel{false};
};
// makes the game find a checked copy where it is, by a link in place of or inside "assets"
bool Link(const Check& good, const fs::path& exe_dir, std::string& error);
// copies it into "assets"; nothing half copied stays behind
bool Copy(const Check& good, const fs::path& exe_dir, Progress& progress, std::string& error);

}  // namespace ae::source
