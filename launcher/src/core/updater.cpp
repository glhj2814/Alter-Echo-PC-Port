#include "core/updater.h"

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <sstream>

#include "core/download.h"
#include "core/http.h"
#include "core/json.h"
#include "core/launch.h"
#include "core/renderers.h"

namespace ae::update {

namespace {

constexpr uint64_t kMaxZip = 2ull << 30;
// the player's own things: never replaced, whatever a release holds
const char* const kKeep[] = {"assets", "settings.toml", "launcher.toml", "crash_upload.json", "crashlogs", "crashdumps",
                             "logs", "textures", "sounds", "movies", "captures", "update", "mods", "renderers", "alterecho.dll", "alterecho.ico", "alterecho_built.txt"};
const wchar_t* const kMustHave[] = {L"AlterEcho.exe", L"AlterEchoLauncher.exe"};

fs::path Folder(const fs::path& exe_dir) { return exe_dir / "update"; }
fs::path Zip(const fs::path& exe_dir) { return Folder(exe_dir) / "update.zip"; }
fs::path Marker(const fs::path& exe_dir) { return Folder(exe_dir) / "installing"; }

bool Kept(const fs::path& relative) {
    std::string top = Lower(Utf8(*relative.begin()));
    if (top.starts_with("hdd")) return true;  // the saves
    return std::any_of(std::begin(kKeep), std::end(kKeep), [&](const char* k) { return top == k; });
}

std::vector<unsigned long> Numbers(const std::string& tag) {
    std::vector<unsigned long> out;
    std::istringstream s(tag.starts_with("v") || tag.starts_with("V") ? tag.substr(1) : tag);
    for (std::string part; std::getline(s, part, '.');) out.push_back(std::strtoul(part.c_str(), nullptr, 10));
    return out;
}

// a .sha256 file: the hash alone, or lines of "hash  name"
std::string ReadHash(const std::string& text, const std::string& name) {
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
        std::istringstream words(line);
        std::string hash, file;
        words >> hash >> file;
        if (!ValidSha256(hash)) continue;
        if (file.starts_with("*")) file.erase(0, 1);
        if (file.empty() || file == name) return Lower(hash);
    }
    return {};
}

// the names in a zip, from its central directory; false for anything unusual
bool SafeZip(const fs::path& zip, uint64_t& bytes, std::string& error) {
    HANDLE f = CreateFileW(zip.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    LARGE_INTEGER size{};
    error = "The update file is not a zip this launcher can unpack.";
    if (f == INVALID_HANDLE_VALUE || !GetFileSizeEx(f, &size)) return false;
    auto read = [&](uint64_t at, std::vector<uint8_t>& out) {
        LARGE_INTEGER to{};
        to.QuadPart = LONGLONG(at);
        DWORD got = 0;
        return SetFilePointerEx(f, to, nullptr, FILE_BEGIN) && ::ReadFile(f, out.data(), DWORD(out.size()), &got, nullptr) && got == out.size();
    };
    auto u16 = [](const uint8_t* p) { return uint32_t(p[0] | p[1] << 8); };
    auto u32 = [&](const uint8_t* p) { return u16(p) | u16(p + 2) << 16; };
    std::vector<uint8_t> tail(size_t(std::min<int64_t>(size.QuadPart, 65557)));
    bool ok = tail.size() >= 22 && read(uint64_t(size.QuadPart) - tail.size(), tail);
    size_t end = ok ? tail.size() - 22 : 0;
    while (ok && std::memcmp(&tail[end], "PK\5\6", 4) != 0) {
        if (!end) ok = false;
        else end--;
    }
    std::vector<uint8_t> dir;
    if (ok) {
        dir.resize(u32(&tail[end + 12]));
        uint64_t at = u32(&tail[end + 16]);
        ok = !dir.empty() && at + dir.size() <= uint64_t(size.QuadPart) && read(at, dir);
    }
    CloseHandle(f);
    bytes = 0;
    for (size_t i = 0; ok && i < dir.size();) {
        if (i + 46 > dir.size() || std::memcmp(&dir[i], "PK\1\2", 4) != 0) return false;
        uint32_t n = u16(&dir[i + 28]);
        if (i + 46 + n > dir.size() || u32(&dir[i + 24]) == 0xFFFFFFFF) return false;
        std::string name(reinterpret_cast<char*>(&dir[i + 46]), n);
        std::replace(name.begin(), name.end(), '\\', '/');
        bool link = (u32(&dir[i + 38]) >> 28) == 0xA;  // a unix symbolic link
        if (link || name.empty() || name[0] == '/' || name.find(':') != std::string::npos || ("/" + name + "/").find("/../") != std::string::npos) {
            error = "The update file has an unsafe file name in it: " + name;
            return false;
        }
        bytes += u32(&dir[i + 24]);
        i += 46 + n + u16(&dir[i + 30]) + u16(&dir[i + 32]);
    }
    if (ok) error.clear();
    return ok;
}

bool Move(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    // a running program can be renamed, not written over
    return MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

// every file in backup goes back where it was
bool PutBack(const fs::path& exe_dir) {
    fs::path backup = Folder(exe_dir) / "backup";
    std::error_code ec;
    std::vector<fs::path> files;
    for (auto& e : fs::recursive_directory_iterator(backup, ec))
        if (e.is_regular_file(ec)) files.push_back(e.path());
    bool ok = true;
    int n = 0;
    for (const fs::path& file : files) {
        fs::path to = exe_dir / file.lexically_relative(backup);
        // the launcher that runs now may be the new one
        if (fs::exists(to, ec)) Move(to, Folder(exe_dir) / "undone" / std::to_wstring(n++));
        ok &= Move(file, to);
    }
    return ok;
}

}  // namespace

bool SetUp(const LauncherConfig& c) { return !c.update_repo.empty(); }

bool IsVersion(const std::string& tag) {
    std::string t = tag.starts_with("v") || tag.starts_with("V") ? tag.substr(1) : tag;
    return !t.empty() && t.size() < 32 && t.find_first_not_of("0123456789.") == std::string::npos && t.front() != '.' && t.back() != '.';
}

int CompareVersions(const std::string& a, const std::string& b) {
    auto x = Numbers(a), y = Numbers(b);
    x.resize(std::max(x.size(), y.size()));
    y.resize(x.size());
    return x < y ? -1 : x > y ? 1 : 0;
}

Found Check(const LauncherConfig& c, const std::string& current, Release& release, std::string& error) {
    release = {};
    if (!SetUp(c)) return Found::NotSetUp;
    if (!ValidRepo(c.update_repo)) {
        error = "update_repo in launcher.toml is not in the form owner/name.";
        return Found::Failed;
    }
    bool local = http::Loopback(c.update_api);
    if (!local && c.update_api != "https://api.github.com") {
        error = "update_api in launcher.toml is not GitHub's.";
        return Found::Failed;
    }
    std::string text;
    int status = 0;
    if (!http::GetText(c.update_api + "/repos/" + c.update_repo + "/releases/latest", 8 << 20, text, status, error)) {
        if (status == 404) error = "The repository " + c.update_repo + " was not found or has no release yet.";
        if (status == 403 || status == 429) error = "GitHub takes no more requests from this connection for now. Try again in an hour.";
        return Found::Failed;
    }
    json::Value v;
    if (!json::Parse(text, v) || v["tag_name"].Text().empty()) {
        error = "GitHub's answer could not be read.";
        return Found::Failed;
    }
    release.tag = v["tag_name"].Text();
    release.notes = v["body"].Text();
    // files only from the repository itself
    std::string home = local ? c.update_api + "/" : "https://github.com/" + Lower(c.update_repo) + "/";
    if (v["html_url"].Text().starts_with("https://github.com/")) release.page = v["html_url"].Text();
    if (!IsVersion(release.tag)) {
        error = "The newest release is called " + release.tag + ", which is not a version number, so it cannot be compared.";
        return Found::Failed;
    }
    if (CompareVersions(release.tag, current) <= 0) return Found::UpToDate;

    std::string sum_url;
    for (const json::Value& a : v["assets"].items) {
        std::string name = a["name"].Text(), url = a["browser_download_url"].Text();
        if (!Lower(url).starts_with(home)) continue;
        if (name == c.update_asset) {
            release.zip_url = url;
            release.zip_bytes = uint64_t(std::max(a["size"].Number(), 0.0));
        }
        if (name == c.update_asset + ".sha256") sum_url = url;
    }
    if (release.zip_url.empty()) {
        release.problem = "This release has no " + c.update_asset + ".";
    } else if (sum_url.empty()) {
        release.problem = "This release has no SHA-256 published for " + c.update_asset + ", so it will not be downloaded.";
    } else if (!http::GetText(sum_url, 64 << 10, text, status, error)) {
        release.problem = "The release's SHA-256 could not be read: " + error;
        error.clear();
    } else if (release.sha256 = ReadHash(text, c.update_asset); release.sha256.empty()) {
        release.problem = "The release's SHA-256 file has no valid entry for " + c.update_asset + ", so it will not be downloaded.";
    }
    return Found::Newer;
}

bool Fetch(const Release& release, const fs::path& exe_dir, Work& work, std::string& error) {
    if (!release.problem.empty()) {
        error = release.problem;
        return false;
    }
    if (release.zip_bytes && FreeSpace(exe_dir) < release.zip_bytes + (64ull << 20)) {
        error = "Not enough space on the drive for the update.";
        return false;
    }
    work.Step("Downloading " + release.tag);
    uint64_t limit = release.zip_bytes ? std::min(release.zip_bytes, kMaxZip) : kMaxZip;
    return DownloadVerified({release.zip_url, release.sha256, limit, Zip(exe_dir)}, work, error);
}

bool Install(const Release& release, const fs::path& exe_dir, Work& work, std::string& error) {
    std::error_code ec;
    fs::path folder = Folder(exe_dir), staged = folder / "staged", backup = folder / "backup", zip = Zip(exe_dir);
    if (launch::Running(exe_dir)) {
        error = "Close the game first.";
        return false;
    }
    // no one may change the zip between the check and the unpacking
    HANDLE hold = CreateFileW(zip.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    struct Closer {
        HANDLE h;
        ~Closer() {
            if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        }
    };
    {
        Closer closer{hold};
        work.Step("Checking the download");
        if (hold == INVALID_HANDLE_VALUE || !ValidSha256(release.sha256) || Sha256File(zip) != Lower(release.sha256)) {
            error = "The downloaded file does not match its published SHA-256. Nothing was changed.";
            return false;
        }
        uint64_t bytes = 0;
        if (!SafeZip(zip, bytes, error)) return false;
        if (FreeSpace(exe_dir) < bytes + (64ull << 20)) {
            error = "Not enough space: unpacking takes " + SizeText(bytes) + ".";
            return false;
        }
        work.Step("Unpacking");
        fs::remove_all(staged, ec);
        fs::remove_all(backup, ec);
        fs::create_directories(staged, ec);
        wchar_t system[MAX_PATH];
        GetSystemDirectoryW(system, MAX_PATH);
        RunResult r;
        if (!Run(fs::path(system) / "tar.exe", L"-xf ..\\update.zip", staged, r, 600000) || r.code != 0) {
            error = "Unpacking the update failed. " + r.output;
            fs::remove_all(staged, ec);
            return false;
        }
    }
    std::vector<fs::path> files;
    for (auto& e : fs::recursive_directory_iterator(staged, ec)) {
        if (IsLink(e.path())) {
            error = "The update has a link in it, which is not allowed.";
            fs::remove_all(staged, ec);
            return false;
        }
        fs::path relative = e.path().lexically_relative(staged);
        if (e.is_regular_file(ec) && !Kept(relative)) files.push_back(relative);
    }
    // the installed renderers have to be the new game's too
    renderers::Set installed = renderers::Installed(exe_dir);
    std::vector<fs::path> copies;
    for (renderers::Id id : renderers::kAll) {
        if (!installed[size_t(id)]) continue;
        fs::path from = fs::path("renderer_store") / renderers::Key(id), to = fs::path("renderers") / renderers::Key(id);
        for (const fs::path& f : files) {
            if (f.parent_path() != from) continue;
            fs::create_directories(staged / to, ec);
            if (!fs::copy_file(staged / f, staged / to / f.filename(), fs::copy_options::overwrite_existing, ec)) {
                error = "Unpacking the renderers failed: " + LastErrorText(uint32_t(ec.value()));
                fs::remove_all(staged, ec);
                return false;
            }
            copies.push_back(to / f.filename());
        }
    }
    files.insert(files.end(), copies.begin(), copies.end());
    for (const wchar_t* name : kMustHave)
        if (std::find(files.begin(), files.end(), fs::path(name)) == files.end()) {
            error = Utf8(std::wstring_view(name)) + " is missing from the update. Nothing was changed.";
            fs::remove_all(staged, ec);
            return false;
        }
    // the launcher last: until then the old one can still put everything back
    std::stable_partition(files.begin(), files.end(), [](const fs::path& p) { return p != fs::path(kMustHave[1]); });

    work.Step("Installing " + release.tag);
    if (work.Cancelled() || !WriteFileAtomic(Marker(exe_dir), release.tag, error)) {
        if (error.empty()) error = "Stopped.";
        return false;
    }
    bool ok = true;
    for (size_t i = 0; ok && i < files.size(); i++) {
        fs::path to = exe_dir / files[i];
        ok = !fs::exists(to, ec) || Move(to, backup / files[i]);
        ok = ok && Move(staged / files[i], to);
        if (!ok) error = "Could not replace " + Utf8(files[i]) + ": " + LastErrorText(GetLastError());
        work.Report(i + 1, files.size());
    }
    if (!ok) {
        if (PutBack(exe_dir)) {
            DeleteFileW(Marker(exe_dir).c_str());
            error += " The old version was put back.";
        } else {
            error += " Some old files are still in update\\backup; start the launcher again to put them back.";
        }
        fs::remove_all(staged, ec);
        return false;
    }
    DeleteFileW(Marker(exe_dir).c_str());
    return true;
}

void CleanUp(const fs::path& exe_dir) {
    std::error_code ec;
    fs::path folder = Folder(exe_dir);
    if (!fs::exists(folder, ec)) return;
    if (fs::exists(Marker(exe_dir), ec)) {
        if (!PutBack(exe_dir)) return;  // tried again at the next start
        DeleteFileW(Marker(exe_dir).c_str());
    }
    for (const char* name : {"backup", "staged", "undone", "update.zip", "update.zip.part"}) fs::remove_all(folder / name, ec);
    fs::remove(folder, ec);
}

}  // namespace ae::update
