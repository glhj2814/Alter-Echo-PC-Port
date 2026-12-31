#include "app/mods.h"

#include <algorithm>
#include <string>
#include <system_error>

#include "app/app.h"
#include "core/log.h"

namespace app::mods {

namespace fs = std::filesystem;

namespace {

std::string Utf8(const fs::path& p) {
    std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

std::vector<fs::path> Find() {
    std::vector<fs::path> found;
    if (!Get().mods) return found;
    std::error_code ec;
    for (fs::directory_iterator it(ExeDir() / "mods", ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code unread;
        if (it->is_directory(unread) && it->path().filename().native().front() != L'_') found.push_back(it->path());
    }
    std::sort(found.begin(), found.end());
    for (const fs::path& p : found) LOGR("mod: %s", Utf8(p.filename()).c_str());
    return found;
}

}  // namespace

std::vector<fs::path> Folders(const char* kind) {
    static const std::vector<fs::path> mods = Find();
    std::vector<fs::path> folders;
    for (const fs::path& mod : mods) {
        std::error_code ec;
        if (fs::is_directory(mod / kind, ec)) folders.push_back(mod / kind);
    }
    return folders;
}

}  // namespace app::mods
