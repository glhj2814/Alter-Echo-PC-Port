#pragma once
#include <string>

#include "core/settings.h"
#include "core/util.h"
#include "core/work.h"

// New versions from the GitHub Releases of the repository named in launcher.toml. Check asks for the newest release, Fetch downloads and verifies it, Install puts it in place.
namespace ae::update {

struct Release {
    std::string tag;
    std::string notes;
    std::string page;       // the release's web page
    std::string zip_url;
    uint64_t zip_bytes = 0;
    std::string sha256;     // published beside the zip; empty: missing, and it will not be installed
    std::string problem;    // why it cannot be installed
};
enum class Found { NotSetUp, Failed, UpToDate, Newer };

bool SetUp(const LauncherConfig& c);
int CompareVersions(const std::string& a, const std::string& b);  // v1.2.3; below 0 when a is older
bool IsVersion(const std::string& tag);

// asks nothing when no repository is set
Found Check(const LauncherConfig& c, const std::string& current, Release& release, std::string& error);
bool Fetch(const Release& release, const fs::path& exe_dir, Work& work, std::string& error);
// unpacks the verified zip and swaps the files in; the game must not be running. On failure the old files are put back
bool Install(const Release& release, const fs::path& exe_dir, Work& work, std::string& error);
// at the launcher's start: puts back what a cut off install left, and removes the files of a finished one
void CleanUp(const fs::path& exe_dir);

}  // namespace ae::update
