#include "core/renderers.h"

#include <windows.h>

#include <algorithm>

#include "core/settings.h"
#include "core/toml_edit.h"

namespace ae::renderers {

namespace {

constexpr struct {
    const char* key;
    const char* name;
} kNames[kCount] = {{"d3d12", "DirectX 12"}, {"d3d11", "DirectX 11"}, {"vulkan", "Vulkan"}};

fs::path Store(const fs::path& exe_dir, Id id) { return exe_dir / "renderer_store" / Key(id); }
fs::path Target(const fs::path& exe_dir, Id id) { return exe_dir / "renderers" / Key(id); }
fs::path Dll(Id id) { return std::string("AlterEcho_") + Key(id) + ".dll"; }
fs::path With(fs::path p, const wchar_t* more) { return p += more; }

std::vector<fs::path> Files(const fs::path& dir) {
    std::vector<fs::path> files;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(dir, ec))
        if (e.is_regular_file(ec)) files.push_back(e.path().filename());
    return files;
}

bool Same(const fs::path& a, const fs::path& b) {
    std::error_code ec, ec2;
    if (fs::file_size(a, ec) != fs::file_size(b, ec2) || ec || ec2) return false;
    std::string x = Sha256File(a);
    return !x.empty() && x == Sha256File(b);
}

State LookAt(const fs::path& exe_dir, Id id, bool stored) {
    std::error_code ec;
    fs::path to = Target(exe_dir, id), from = Store(exe_dir, id);
    if (!fs::exists(to / Dll(id), ec)) return State::Missing;
    if (!stored) return fs::file_size(to / Dll(id), ec) && !ec ? State::Ready : State::Broken;
    for (const fs::path& f : Files(from))
        if (!Same(from / f, to / f)) return State::Broken;
    return State::Ready;
}

// a folder in place of another, which stays as .old until the change is done
bool Rename(const fs::path& from, const fs::path& to, std::string& error) {
    if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH)) return true;
    DWORD code = GetLastError();
    error = code == ERROR_ACCESS_DENIED || code == ERROR_SHARING_VIOLATION
                ? "The renderer's files are in use. Close the game first."
                : "The renderers folder cannot be changed: " + LastErrorText(code);
    return false;
}

bool Put(const fs::path& exe_dir, Id id, std::string& error) {
    fs::path from = Store(exe_dir, id), to = Target(exe_dir, id), fresh = With(to, L".new");
    std::error_code ec;
    if (!fs::exists(from / Dll(id), ec)) {
        error = std::string(Name(id)) + " is missing from the renderer_store folder. Install the port again.";
        return false;
    }
    fs::remove_all(fresh, ec);
    fs::create_directories(fresh, ec);
    for (const fs::path& f : Files(from)) {
        if (!ec) fs::copy_file(from / f, fresh / f, ec);
        if (ec) break;
    }
    if (ec) {
        error = std::string("Copying ") + Name(id) + " failed: " + LastErrorText(uint32_t(ec.value()));
        fs::remove_all(fresh, ec);
        return false;
    }
    bool ok = !fs::exists(to, ec) || Rename(to, With(to, L".old"), error);
    ok = ok && Rename(fresh, to, error);
    if (!ok) fs::remove_all(fresh, ec);
    return ok;
}

// after a change: what was replaced goes, or, when undoing, comes back
void Settle(const fs::path& exe_dir, bool undo) {
    std::error_code ec;
    for (Id id : kAll) {
        fs::path to = Target(exe_dir, id), old = With(to, L".old");
        fs::remove_all(With(to, L".new"), ec);
        if (!fs::exists(old, ec)) continue;
        if (undo || !fs::exists(to, ec)) {
            fs::remove_all(to, ec);
            MoveFileExW(old.c_str(), to.c_str(), 0);
        } else {
            fs::remove_all(old, ec);
        }
    }
}

fs::path FirstFile(const fs::path& exe_dir) { return exe_dir / "renderers" / "default.txt"; }
// there while Apply works: a cut off change is undone at the next start
fs::path Marker(const fs::path& exe_dir) { return exe_dir / "renderers" / "changing"; }

}  // namespace

const char* Key(Id id) { return kNames[size_t(id)].key; }
const char* Name(Id id) { return kNames[size_t(id)].name; }

bool FromKey(const std::string& key, Id& id) {
    for (Id i : kAll)
        if (key == Key(i)) {
            id = i;
            return true;
        }
    return false;
}

Places Look(const fs::path& exe_dir) {
    Places places;
    std::error_code ec;
    for (Id id : kAll) {
        Place& p = places[size_t(id)];
        p.stored = fs::exists(Store(exe_dir, id) / Dll(id), ec);
        p.state = LookAt(exe_dir, id, p.stored);
    }
    return places;
}

Set Installed(const fs::path& exe_dir) {
    Set set{};
    std::error_code ec;
    for (Id id : kAll) set[size_t(id)] = fs::exists(Target(exe_dir, id) / Dll(id), ec);
    return set;
}

bool First(const fs::path& exe_dir, Id& id) {
    std::string text;
    if (!ReadFile(FirstFile(exe_dir), text)) return false;
    text.erase(std::find_if(text.begin(), text.end(), [](char c) { return c == '\r' || c == '\n' || c == ' '; }), text.end());
    return FromKey(text, id) && Installed(exe_dir)[size_t(id)];
}

bool Apply(const fs::path& exe_dir, const Set& wanted, Id first, std::string& error) {
    error.clear();
    if (!wanted[size_t(first)]) {
        error = "The game needs at least one renderer.";
        return false;
    }
    std::error_code ec;
    fs::create_directories(exe_dir / "renderers", ec);
    Settle(exe_dir, fs::exists(Marker(exe_dir), ec));
    Places now = Look(exe_dir);
    if (!WriteFileAtomic(Marker(exe_dir), "", error)) return false;
    bool ok = true;
    Set added{};
    for (Id id : kAll) {
        if (!ok || !wanted[size_t(id)] || now[size_t(id)].state == State::Ready) continue;
        ok = Put(exe_dir, id, error);
        added[size_t(id)] = ok && now[size_t(id)].state == State::Missing;
    }
    for (Id id : kAll) {
        fs::path to = Target(exe_dir, id);
        if (ok && !wanted[size_t(id)] && fs::exists(to, ec)) ok = Rename(to, With(to, L".old"), error);
    }
    ok = ok && WriteFileAtomic(FirstFile(exe_dir), std::string(Key(first)) + "\n", error);
    if (ok) {
        DeleteFileW(Marker(exe_dir).c_str());  // from here on it is done
        for (Id id : kAll) {
            fs::remove_all(With(Target(exe_dir, id), L".old"), ec);
            fs::remove_all(With(Target(exe_dir, id), L".new"), ec);
        }
        return true;
    }
    for (Id id : kAll)
        if (added[size_t(id)]) fs::remove_all(Target(exe_dir, id), ec);
    Settle(exe_dir, true);
    DeleteFileW(Marker(exe_dir).c_str());
    return false;
}

void CleanUp(const fs::path& exe_dir) {
    std::error_code ec;
    if (fs::exists(exe_dir / "renderers", ec)) {
        bool cut = fs::exists(Marker(exe_dir), ec);
        for (Id id : kAll) {
            fs::path to = Target(exe_dir, id), old = With(to, L".old");
            fs::remove_all(With(to, L".new"), ec);
            // done, but for these: a finished change removes what it took out
            if (!cut) fs::remove_all(old, ec);
        }
        if (cut) {
            Settle(exe_dir, true);
            DeleteFileW(Marker(exe_dir).c_str());
        }
        return;
    }
    TomlFile settings(exe_dir / "settings.toml");
    Id id{};
    std::string error;
    if (!settings.Exists() || !FromKey(settings::RendererName(settings.Table()), id)) return;  // the player is asked
    if (!fs::exists(Store(exe_dir, id) / Dll(id), ec)) return;
    Set one{};
    one[size_t(id)] = true;
    if (!Apply(exe_dir, one, id, error)) return;
    // the shader compiler was beside the game then
    for (const char* name : {"dxcompiler.dll", "dxil.dll"}) fs::remove(exe_dir / name, ec);
}

}  // namespace ae::renderers
