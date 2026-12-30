#include "core/game_source.h"

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <memory>

#include "kernel/disc.h"

namespace ae::source {

namespace {

constexpr wchar_t kXbe[] = L"default.xbe";
constexpr wchar_t kLinkName[] = L"Alter Echo.iso";
constexpr wchar_t kPartName[] = L"Alter Echo.iso.part";
const char* const kNeeded[] = {"clf", "orf", "bik"};  // of the folders in ODB Data\ODB MEDIA
const char kMedia[] = "ODB Data\\ODB MEDIA";

bool IsIsoName(const fs::path& p) { return Lower(Utf8(p.extension())) == ".iso"; }

uint64_t SizeOf(const fs::path& p) {
    std::error_code ec;
    uint64_t n = fs::file_size(p, ec);
    return ec ? 0 : n;
}

void AddLevel(std::vector<std::string>& levels, const std::string& name) {
    // L00_A1.clf; the menus have a file of their own
    if (name.size() > 4 && Lower(name.substr(name.size() - 4)) == ".clf" && (name[0] == 'L' || name[0] == 'l') &&
        name[1] >= '0' && name[1] <= '9')
        levels.push_back(name.substr(0, name.size() - 4));
}

// what default.xbe says about the copy; Good when it is the right one
void Judge(const std::string& xbe, Check& c) {
    XbeInfo info;
    c.sha256 = Sha256(xbe.data(), xbe.size());
    c.xbe_sha1 = Sha1(xbe.data(), xbe.size());
    if (!ReadXbe(xbe, info)) {
        c.verdict = Verdict::Damaged;
        c.message = "Its default.xbe is damaged or is not an Xbox program.";
        return;
    }
    c.title_id = info.title_id;
    c.title = info.title;
    if (c.sha256 == kXbeSha256) {
        c.verdict = Verdict::Good;
        c.message = "This is the right version of Alter Echo.";
    } else if (c.title_id == kTitleId) {
        c.verdict = Verdict::OtherVersion;
        c.message = "This is Alter Echo, but a different version from the one this port was made for. It needs the original, "
                    "unchanged USA release. Another region's disc, or a copy with a changed default.xbe, will not work.";
    } else {
        c.verdict = Verdict::OtherGame;
        c.message = "This is a different game" + (c.title.empty() ? std::string() : ": " + c.title) + ".";
    }
}

struct DiscCheck {
    uint64_t end = 0;  // the last byte any file needs
    void Walk(const kernel::Disc::Entry& e) {
        end = std::max(end, e.offset + e.size);
        for (auto& child : e.children) Walk(child);
    }
};

Check ExamineIso(const fs::path& path) {
    Check c;
    c.path = path;
    c.iso = true;
    c.bytes = SizeOf(path);
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        c.verdict = Verdict::Unreadable;
        c.message = "The file cannot be opened: " + LastErrorText(GetLastError());
        return c;
    }
    CloseHandle(f);
    kernel::Disc disc;
    std::string why;
    if (!disc.Open(path, why)) {
        bool folders = why.find("folders") != std::string::npos;
        c.verdict = folders ? Verdict::Damaged : Verdict::NotAnImage;
        std::string ext = Lower(Utf8(path.extension()));
        bool archive = ext == ".zip" || ext == ".7z" || ext == ".rar";
        c.message = folders   ? "This Xbox disc image is damaged or incomplete: its list of files cannot be read."
                    : archive ? "This is a compressed archive. Unpack it first, then pick the .iso inside."
                              : "This is not an Xbox disc image, or its beginning is missing.";
        return c;
    }
    DiscCheck all;
    all.Walk(*disc.Find(""));
    if (all.end > c.bytes) {
        c.verdict = Verdict::Damaged;
        c.message = "This disc image is incomplete: it is " + SizeText(c.bytes) + ", but its files reach " +
                    SizeText(all.end) + ". The copy or download was cut short.";
        return c;
    }
    std::vector<uint8_t> xbe;
    if (!disc.Load("default.xbe", xbe)) {
        c.verdict = Verdict::NoGame;
        c.message = "This Xbox disc image has no default.xbe, so there is no game on it.";
        return c;
    }
    Judge({xbe.begin(), xbe.end()}, c);
    if (c.verdict != Verdict::Good) return c;
    for (const char* name : kNeeded) {
        const auto* e = disc.Find(std::string(kMedia) + "\\" + name);
        if (e && e->dir && !e->children.empty()) continue;
        c.verdict = Verdict::Incomplete;
        c.message = std::string("The game's folder ") + kMedia + "\\" + name + " is missing from this disc image.";
        return c;
    }
    for (auto& e : disc.Find(std::string(kMedia) + "\\clf")->children) AddLevel(c.levels, e.name);
    return c;
}

Check ExamineFolder(const fs::path& path) {
    Check c;
    c.path = path;
    std::error_code ec;
    std::string xbe;
    if (!fs::exists(path / kXbe, ec)) {
        // a folder with the disc image in it
        Check best;
        for (auto& e : fs::directory_iterator(path, ec)) {
            if (!IsIsoName(e.path()) || !e.is_regular_file(ec)) continue;
            Check iso = ExamineIso(e.path());
            if (iso.verdict == Verdict::Good) return iso;
            if (best.path.empty() || best.verdict == Verdict::NotAnImage) best = iso;
        }
        if (!best.path.empty()) {
            best.message = Utf8(best.path.filename()) + ": " + best.message;
            return best;
        }
        c.verdict = Verdict::NoGame;
        c.message = "There is no default.xbe or .iso in this folder. Pick the folder that has default.xbe directly in it.";
        for (fs::path up = path.parent_path(); up.has_relative_path(); up = up.parent_path()) {
            if (!fs::exists(up / kXbe, ec)) continue;
            c.message = "There is no default.xbe in this folder, but there is one further up. Pick " + Utf8(up) + " instead.";
            break;
        }
        return c;
    }
    if (!ReadFile(path / kXbe, xbe)) {
        c.verdict = Verdict::Unreadable;
        c.message = "default.xbe in this folder cannot be opened.";
        return c;
    }
    Judge(xbe, c);
    if (c.verdict != Verdict::Good) return c;
    for (const char* name : kNeeded) {
        fs::path dir = path / kMedia / name;
        if (fs::is_directory(dir, ec) && !fs::is_empty(dir, ec)) continue;
        c.verdict = Verdict::Incomplete;
        c.message = std::string("This is the right version, but the folder ") + kMedia + "\\" + name + " is missing or empty. Extract the whole disc.";
        return c;
    }
    for (auto& e : fs::directory_iterator(path / kMedia / "clf", ec)) AddLevel(c.levels, Utf8(e.path().filename()));
    std::sort(c.levels.begin(), c.levels.end());
    return c;
}

// what a copy of the folder takes, without following links out of it
uint64_t FolderBytes(const fs::path& path, const std::atomic<bool>& cancel) {
    uint64_t n = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(path, ec), end; it != end && !cancel; it.increment(ec)) {
        if (ec) break;
        if (it->is_regular_file(ec)) n += it->file_size(ec);
    }
    return n;
}

// takes the way free for a new "assets": a link or an empty folder goes, anything else stays
struct Slot {
    fs::path assets;
    fs::path old_target;  // of a link taken away, to put back when what follows fails
    bool had_folder = false;

    bool Clear(std::string& error) {
        std::error_code ec;
        if (IsLink(assets)) {
            old_target = fs::read_symlink(assets, ec);
        } else if (fs::exists(assets, ec)) {
            if (!fs::is_empty(assets, ec) || ec) {
                error = "The folder " + Utf8(assets) + " already has other files in it. Move them away and try again, or pick a "
                        "copy of the game inside it.";
                return false;
            }
            had_folder = true;
        } else {
            return true;
        }
        // removes a link or an empty folder, never what a link leads to
        if (!RemoveDirectoryW(assets.c_str()) && !DeleteFileW(assets.c_str())) {
            error = "Could not replace " + Utf8(assets) + ": " + LastErrorText(GetLastError());
            return false;
        }
        return true;
    }
    void Restore() {
        std::string ignored;
        std::error_code ec;
        if (fs::exists(assets, ec) && !IsLink(assets) && !fs::is_empty(assets, ec)) return;
        RemoveDirectoryW(assets.c_str());
        std::wstring t = old_target.wstring();
        if (t.starts_with(L"\\??\\") || t.starts_with(L"\\\\?\\")) t = t.substr(4);
        if (!t.empty()) MakeJunction(assets, t, ignored);
        else if (had_folder) CreateDirectoryW(assets.c_str(), nullptr);
    }
};

bool SameFile(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    return fs::equivalent(a, b, ec) && !ec;
}

// the game looks from its own side: it has to find exactly this copy, or one just as good
bool Confirm(const fs::path& exe_dir, std::string& error) {
    if (Current(exe_dir).verdict == Verdict::Good) return true;
    error = "The game would not find its files that way.";
    return false;
}

}  // namespace

bool ReadXbe(const std::string& d, XbeInfo& info) {
    auto u32 = [&](size_t at) {
        uint32_t v = 0;
        if (at + 4 <= d.size()) std::memcpy(&v, d.data() + at, 4);
        return v;
    };
    if (d.size() < 0x180 || std::memcmp(d.data(), "XBEH", 4) != 0) return false;
    uint64_t base = u32(0x104), cert = u32(0x118);
    if (cert < base || cert - base + 0x5C > d.size()) return false;
    size_t at = size_t(cert - base);
    info.title_id = u32(at + 8);
    wchar_t name[41] = {};
    std::memcpy(name, d.data() + at + 12, 80);
    info.title = Utf8(std::wstring_view(name));
    return true;
}

Check Examine(const fs::path& path) {
    std::error_code ec;
    Check c;
    c.path = path;
    fs::file_status st = path.empty() ? fs::file_status(fs::file_type::not_found) : fs::status(path, ec);
    if (st.type() == fs::file_type::not_found) {
        c.message = "There is nothing at this location.";
        return c;
    }
    if (st.type() == fs::file_type::directory) return ExamineFolder(path);
    if (st.type() != fs::file_type::regular) {
        c.verdict = Verdict::Unreadable;
        c.message = "This location cannot be read.";
        return c;
    }
    // default.xbe itself stands for its folder
    if (Lower(Utf8(path.filename())) == "default.xbe") return ExamineFolder(path.parent_path());
    return ExamineIso(path);
}

fs::path FindAssets(const fs::path& exe_dir) {
    fs::path dir = exe_dir;
    std::error_code ec;
    for (int i = 0; i < 6; i++) {
        if (fs::is_directory(dir / "assets", ec)) return dir / "assets";
        if (!dir.has_parent_path() || dir.parent_path() == dir) break;
        dir = dir.parent_path();
    }
    return {};
}

Check Current(const fs::path& exe_dir) {
    fs::path assets = FindAssets(exe_dir);
    std::error_code ec;
    Check first;
    if (!assets.empty() && fs::exists(assets / kXbe, ec)) {
        first = ExamineFolder(assets);
        if (first.verdict == Verdict::Good || first.verdict == Verdict::Incomplete) return first;
    }
    std::vector<fs::path> isos;
    if (!assets.empty())
        for (auto& e : fs::directory_iterator(assets, ec))
            if (IsIsoName(e.path()) && e.is_regular_file(ec)) isos.push_back(e.path());
    std::sort(isos.begin(), isos.end());
    for (const fs::path& iso : isos) {
        Check c = ExamineIso(iso);
        if (c.verdict == Verdict::Good) return c;
        if (first.path.empty() || first.verdict == Verdict::NotAnImage) first = c;
    }
    if (first.path.empty()) first.message = "The game files have not been set up yet.";
    return first;
}

bool Link(const Check& good, const fs::path& exe_dir, std::string& error) {
    if (good.verdict != Verdict::Good) {
        error = good.message;
        return false;
    }
    std::error_code ec;
    fs::path from = fs::absolute(good.path, ec).lexically_normal();
    Slot slot{exe_dir / "assets"};
    // the game would find it already
    if (fs::path now = FindAssets(exe_dir); !now.empty() && (SameFile(now, good.iso ? from.parent_path() : from)))
        return Confirm(exe_dir, error);

    if (!good.iso) {
        if (!slot.Clear(error)) return false;
        if (MakeJunction(slot.assets, from, error) && Confirm(exe_dir, error)) return true;
        slot.Restore();
        error = "The folder could not be linked: " + error + " You can copy the files instead.";
        return false;
    }

    // a link to the image itself needs Windows' developer mode; it may sit beside other files
    bool real = fs::is_directory(slot.assets, ec) && !IsLink(slot.assets);
    fs::path link = slot.assets / kLinkName;
    if (real && IsLink(link)) DeleteFileW(link.c_str());
    if (!real) {
        if (!slot.Clear(error)) return false;
        CreateDirectoryW(slot.assets.c_str(), nullptr);
    } else {
        slot.had_folder = true;
    }
    if (!fs::exists(link, ec) &&
        CreateSymbolicLinkW(link.c_str(), from.c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
        if (Confirm(exe_dir, error)) return true;
        DeleteFileW(link.c_str());
    }
    // else "assets" becomes a link to the folder the image is in, which any account may make
    std::string why;
    if (!IsIsoName(from)) why = "The file name has to end in .iso. Rename it, or copy it instead.";
    for (auto& e : fs::directory_iterator(from.parent_path(), ec))
        if (why.empty() && IsIsoName(e.path()) && !FitsAnsi(e.path().filename().wstring()))
            why = "The name of " + Utf8(e.path().filename()) + " has characters the game cannot read. Rename it, or copy it instead.";
    if (why.empty()) {
        bool empty = fs::is_empty(slot.assets, ec);
        if (real && !empty) {
            why = "The folder " + Utf8(slot.assets) + " already has other files in it. Move them away and try again, or copy the "
                  "image instead.";
        } else {
            RemoveDirectoryW(slot.assets.c_str());
            if (MakeJunction(slot.assets, from.parent_path(), why) && Confirm(exe_dir, why)) return true;
            why = "The disc image could not be linked: " + why + " You can copy it instead.";
        }
    }
    slot.Restore();
    error = why;
    return false;
}

namespace {

struct CopyState {
    Progress* progress;
    uint64_t before;
};

DWORD CALLBACK OnCopy(LARGE_INTEGER, LARGE_INTEGER done, LARGE_INTEGER, LARGE_INTEGER, DWORD, DWORD, HANDLE, HANDLE, LPVOID p) {
    auto* s = static_cast<CopyState*>(p);
    s->progress->done = s->before + uint64_t(done.QuadPart);
    return s->progress->cancel ? PROGRESS_CANCEL : PROGRESS_CONTINUE;
}

bool CopyOne(const fs::path& from, const fs::path& to, Progress& progress, std::string& error) {
    CopyState state{&progress, progress.done};
    if (CopyFileExW(from.c_str(), to.c_str(), OnCopy, &state, nullptr, COPY_FILE_FAIL_IF_EXISTS)) {
        SetFileAttributesW(to.c_str(), FILE_ATTRIBUTE_NORMAL);
        return true;
    }
    DWORD code = GetLastError();
    error = code == ERROR_REQUEST_ABORTED ? "Stopped. Nothing was kept." : "Copying " + Utf8(from.filename()) + " failed: " + LastErrorText(code);
    return false;
}

}  // namespace

bool Copy(const Check& good, const fs::path& exe_dir, Progress& progress, std::string& error) {
    if (good.verdict != Verdict::Good) {
        error = good.message;
        return false;
    }
    std::error_code ec;
    Slot slot{exe_dir / "assets"};
    fs::path from = fs::absolute(good.path, ec).lexically_normal();
    bool real = fs::is_directory(slot.assets, ec) && !IsLink(slot.assets);
    fs::path home = good.iso ? from.parent_path() : from;
    if (real && SameFile(slot.assets, home)) return Confirm(exe_dir, error);
    for (fs::path up = exe_dir; !good.iso; up = up.parent_path()) {
        if (SameFile(up, from)) {
            error = "The game's folder is inside this one, so it cannot be copied. Use it where it is instead.";
            return false;
        }
        if (!up.has_relative_path()) break;
    }
    progress.total = good.iso ? good.bytes : FolderBytes(from, progress.cancel);
    uint64_t free = FreeSpace(exe_dir);
    if (free < progress.total + (64ull << 20)) {
        error = "Not enough space: the copy takes " + SizeText(progress.total) + " and " + SizeText(free) + " is free.";
        return false;
    }
    if (good.iso) {
        if (!real) {
            if (!slot.Clear(error)) return false;
            CreateDirectoryW(slot.assets.c_str(), nullptr);
        }
        fs::path part = slot.assets / kPartName, to = slot.assets / kLinkName;
        if (IsLink(to)) DeleteFileW(to.c_str());
        DeleteFileW(part.c_str());  // of a copy that was cut off
        bool ok = CopyOne(from, part, progress, error);
        if (ok && !MoveFileExW(part.c_str(), to.c_str(), 0)) {
            error = Utf8(to) + " exists already.";
            ok = false;
        }
        if (ok && Confirm(exe_dir, error)) return true;
        DeleteFileW(part.c_str());
        slot.Restore();
        return false;
    }
    // beside the final place first, so the game never sees half a copy
    fs::path staging = exe_dir / "assets.part";
    fs::remove_all(staging, ec);
    fs::create_directories(staging, ec);
    bool ok = !ec;
    if (!ok) error = "Could not make the folder " + Utf8(staging);
    fs::recursive_directory_iterator it(from, ec), end;
    if (ec) ok = false;
    for (; ok && it != end; it.increment(ec)) {
        fs::path to = staging / it->path().lexically_relative(from);
        if (it->is_directory(ec)) fs::create_directories(to, ec);
        else if (it->is_regular_file(ec)) ok = CopyOne(it->path(), to, progress, error);
        if (ec) {
            error = "Copying failed: " + LastErrorText(uint32_t(ec.value()));
            ok = false;
        }
    }
    if (ok && slot.Clear(error)) {
        if (MoveFileExW(staging.c_str(), slot.assets.c_str(), 0) && Confirm(exe_dir, error)) return true;
        if (error.empty()) error = "Could not move the copy into place.";
        slot.Restore();
    }
    fs::remove_all(staging, ec);
    return false;
}

}  // namespace ae::source
