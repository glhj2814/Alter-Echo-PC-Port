// The level files carry their scripts as relocatable DLLs, 314 different ones. This finds them, gives each a fixed guest
// address, relocates and links them there and appends them to default.xbe, for xbe_recomp to translate with the game.
// The build runs it (CMakeLists.txt), and on a player's PC the first start does (sdk/runtime/app/game_code.cpp).
//   script_image <game folder or .iso> <out folder>
// writes to the out folder, a file only when it changed:
//   default.xbe               the game with the scripts as sections SCRIPTC and SCRIPTD; only xbe_recomp reads it
//   default.xbe.entries.toml  the scripts' entry points, xbe_recomp's --include
//   script_table.h            each script's address, found by its build time, for src/code/script_table.cpp
// The game loads its scripts itself; src/game/scripts.cpp puts each at its address. All three hold data from the game.
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "kernel/disc.h"
#include "xbe/xbe.h"

namespace fs = std::filesystem;

namespace {

using Bytes = std::vector<uint8_t>;

constexpr const char* kXbe = "default.xbe";
constexpr const char* kMedia[] = {"ODB Data", "ODB MEDIA"};
constexpr const char* kFolders[] = {"clf", "orf"};  // the levels, and what every level shares
constexpr size_t kLevelFiles = 52;
constexpr size_t kScripts = 314;
constexpr size_t kCopies = 2918;  // of those, in all files

constexpr uint32_t kBase = 0x600000;  // the first script's address, past the game's image
constexpr uint32_t kPage = 0x1000;

// in default.xbe: the functions the game has for scripts, by name
constexpr uint32_t kApiNames = 0x1E4E08;
constexpr uint32_t kApiAddresses = 0x1E5978;
constexpr uint32_t kApiCountAt = 0x1E5970;
constexpr uint32_t kApiCount = 730;
constexpr uint32_t kApiFirstTwo = 0x1E64E0;  // Alloc and Free: start-up code copies their addresses from here
constexpr uint32_t kApiStub = 0x12A090;      // stands in for a name the game lacks
// A script starts with one int3 slot a function, which its DLLFixupNames overwrites with jumps. The calls to a slot are
// redirected to its function here, so the recompiled scripts call the game directly (a slot reached through a pointer
// is followed at run time, runtime/cpu/dispatch.cpp).
constexpr uint32_t kSlotSize = 5;
constexpr uint32_t kSlotsEnd = 0xE50;

constexpr uint32_t kXbeSectionRow = 56;

std::string Format(const char* format, ...) {
    char text[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    return text;
}

[[noreturn]] void Fail(const std::string& what) { throw std::runtime_error(what); }

// reads and writes that end the program with a message instead of leaving the data
template <typename T>
T Get(const Bytes& d, uint64_t at) {
    if (at + sizeof(T) > d.size()) Fail("its script data ends too early");
    T v;
    std::memcpy(&v, d.data() + at, sizeof(T));
    return v;
}
uint32_t U32(const Bytes& d, uint64_t at) { return Get<uint32_t>(d, at); }
uint16_t U16(const Bytes& d, uint64_t at) { return Get<uint16_t>(d, at); }

void Put32(Bytes& d, uint64_t at, uint32_t v) {
    if (at + 4 > d.size()) Fail("its script data ends too early");
    std::memcpy(d.data() + at, &v, 4);
}

void Append32(Bytes& d, uint32_t v) {
    const uint8_t* p = reinterpret_cast<const uint8_t*>(&v);
    d.insert(d.end(), p, p + 4);
}

std::string Name(const Bytes& d, uint64_t at) {
    if (at >= d.size()) Fail("its script data ends too early");
    const char* s = reinterpret_cast<const char*>(d.data() + at);
    return std::string(s, strnlen(s, d.size() - at));
}

// the game's files, from its extracted folder or its disc image
class Game {
public:
    explicit Game(const fs::path& path) : root_(path) {
        if (fs::is_directory(path)) return;
        disc_ = std::make_unique<kernel::Disc>();
        std::string error;
        if (!disc_->Open(path, error)) Fail(path.string() + ": " + error);
    }

    // the files of a folder under ODB MEDIA, as paths Load takes
    std::vector<std::string> List(const std::string& folder) const {
        std::string dir = std::string(kMedia[0]) + "\\" + kMedia[1] + "\\" + folder;
        std::vector<std::string> files;
        if (disc_) {
            if (const kernel::Disc::Entry* e = disc_->Find(dir); e && e->dir)
                for (const kernel::Disc::Entry& child : e->children)
                    if (!child.dir) files.push_back(dir + "\\" + child.name);
            return files;
        }
        std::error_code ec;
        for (auto& e : fs::directory_iterator(root_ / dir, ec))
            if (e.is_regular_file(ec)) files.push_back(dir + "\\" + e.path().filename().string());
        std::sort(files.begin(), files.end());
        return files;
    }

    // from any thread
    Bytes Load(const std::string& file) const {
        Bytes data;
        if (disc_) {
            if (!disc_->Load(file, data)) Fail(file + " is missing from the disc image or cannot be read");
            return data;
        }
        std::ifstream f(root_ / file, std::ios::binary | std::ios::ate);
        if (!f) Fail(file + " is missing or cannot be read");
        data.resize(size_t(f.tellg()));
        f.seekg(0);
        if (!f.read(reinterpret_cast<char*>(data.data()), std::streamsize(data.size()))) Fail(file + " cannot be read");
        return data;
    }

private:
    fs::path root_;
    std::unique_ptr<kernel::Disc> disc_;
};

struct Section {
    std::string name;
    uint32_t va, vsize, raw, rsize;
    uint32_t placed = 0;  // guest address
};

// a script DLL as its level file has it
struct Script {
    std::string from;  // the first file found with it
    Bytes data;
    uint32_t base = 0;
    uint32_t optional = 0;  // offset of the optional header
    std::vector<Section> sections;
};

// the script DLL whose file starts at `at`; false when there is none
bool ParseScript(const Bytes& d, size_t at, Script& script, uint32_t& time) {
    if (at + 0x40 > d.size()) return false;
    uint32_t pe = U32(d, at + 0x3C);
    if (pe < 0x40 || pe >= 0x400 || at + pe + 4 > d.size() || std::memcmp(&d[at + pe], "PE\0\0", 4)) return false;
    size_t header = at + pe + 4;
    size_t optional = header + 20;
    if (U16(d, header) != 0x14C || U16(d, optional) != 0x10B) return false;  // x86, PE32
    time = U32(d, header + 4);
    script.base = U32(d, optional + 28);
    script.optional = uint32_t(optional - at);
    uint64_t end = U32(d, optional + 60);
    size_t rows = optional + U16(d, header + 16);
    for (uint32_t i = 0; i < U16(d, header + 2); i++) {
        size_t row = rows + 40 * i;
        Section s;
        U32(d, row + 36);
        s.name = std::string(reinterpret_cast<const char*>(&d[row]), strnlen(reinterpret_cast<const char*>(&d[row]), 8));
        s.vsize = U32(d, row + 8);
        s.va = U32(d, row + 12);
        s.rsize = U32(d, row + 16);
        s.raw = U32(d, row + 20);
        end = std::max(end, uint64_t(s.raw) + s.rsize);
        script.sections.push_back(std::move(s));
    }
    if (at + end > d.size()) Fail("a script is cut off");
    script.data.assign(d.begin() + ptrdiff_t(at), d.begin() + ptrdiff_t(at + end));
    return true;
}

// the different scripts of all files by build time; each thread holds one file at a time
std::map<uint32_t, Script> FindScripts(const Game& game, const std::vector<std::string>& files, size_t& copies) {
    std::map<uint32_t, Script> scripts;
    std::mutex lock;
    std::exception_ptr failure;
    std::atomic<size_t> next{0};
    copies = 0;
    auto scan = [&](const std::string& file) {
        Bytes d = game.Load(file);
        for (size_t at = 0; at + 1 < d.size(); at++) {
            const void* m = std::memchr(&d[at], 'M', d.size() - 1 - at);
            if (!m) break;
            at = size_t(static_cast<const uint8_t*>(m) - d.data());
            Script script;
            uint32_t time;
            if (d[at + 1] != 'Z' || !ParseScript(d, at, script, time)) continue;
            script.from = file;
            std::lock_guard hold(lock);
            copies++;
            auto [known, added] = scripts.try_emplace(time, std::move(script));
            if (!added && known->second.data != script.data)
                Fail(Format("its script with build time %08X differs from the one in ", time) + known->second.from);
        }
    };
    auto work = [&] {
        for (size_t i; (i = next++) < files.size();) {
            try {
                scan(files[i]);
            } catch (const std::exception& e) {
                std::lock_guard hold(lock);
                if (!failure) failure = std::make_exception_ptr(std::runtime_error(files[i] + ": " + e.what()));
                next = files.size();
            }
        }
    };
    std::vector<std::thread> threads(std::clamp(std::thread::hardware_concurrency(), 1u, 8u));
    for (std::thread& t : threads) t = std::thread(work);
    for (std::thread& t : threads) t.join();
    if (failure) std::rethrow_exception(failure);
    return scripts;
}

// the game's functions for scripts, by name
std::map<std::string, uint32_t> ScriptApi(const xbe::Image& game) {
    const char* other = "default.xbe is another release of the game: its script functions are not where this one has them";
    auto read = [&](uint32_t va) {
        uint32_t v = 0;
        if (!game.Read32(va, v)) Fail(other);
        return v;
    };
    if (read(kApiCountAt) != kApiCount) Fail(other);
    std::map<std::string, uint32_t> api;
    auto name = [&](uint32_t i) { return game.CStr(read(kApiNames + 4 * i)); };
    for (uint32_t i = 0; i < kApiCount; i++) api[name(i)] = read(kApiAddresses + 4 * i);
    for (uint32_t i = 0; i < 2; i++) api[name(i)] = read(kApiFirstTwo + 4 * i);
    for (auto& [n, address] : api)
        if (!address) Fail(other);
    return api;
}

struct Totals {
    size_t by_relocation = 0;
    size_t calls = 0;
    std::set<std::string> missing;  // names the game lacks
};

// one script at its guest address
class Placed {
public:
    Placed(Script& script, uint32_t at) : d_(script.data), s_(script), at_(at) {
        if (s_.sections.empty() || s_.sections[0].name != ".text" || s_.sections[0].vsize > s_.sections[0].rsize)
            Fail("a script does not start with its code");
        // the game packs sections by file size, also where four scripts' .data is larger than that
        for (Section& s : s_.sections) {
            s.placed = at_ + size_;
            size_ += s.rsize;
        }
    }

    uint32_t Size() const { return size_; }

    void Relocate(std::set<uint32_t>& entries, Totals& totals) {
        const Section& text = s_.sections[0];
        uint32_t delta = at_ - text.va - s_.base;
        uint32_t p = FromRva(U32(d_, s_.optional + 96 + 40));
        uint32_t end = p + U32(d_, s_.optional + 96 + 44);
        while (p < end) {
            uint32_t page = U32(d_, p);
            uint32_t size = U32(d_, p + 4);
            if (!size) break;
            for (uint32_t q = p + 8; q < p + size; q += 2) {
                uint16_t w = U16(d_, q);
                if (w >> 12 == 0) continue;
                if (w >> 12 != 3) Fail("a script has a relocation of an unknown type");
                uint32_t o = FromRva(page + (w & 0xFFF));
                uint32_t v = U32(d_, o) + delta;
                Put32(d_, o, v);
                if (v < at_ + kSlotsEnd || v >= at_ + text.vsize) continue;
                // a pointer to code in the data sections, or pushed or stored by an instruction, is a function's address
                bool in_code = o >= text.raw && o < text.raw + text.rsize;
                if (in_code && !Taken(o)) continue;
                entries.insert(v);
                totals.by_relocation++;
            }
            p += size;
        }
    }

    // its exports are entry points; one of them, DLLFixupNames, has the table of the game functions it calls
    void Link(const std::map<std::string, uint32_t>& api, std::set<uint32_t>& entries, Totals& totals) {
        const Section& text = s_.sections[0];
        uint32_t directory = U32(d_, s_.optional + 96);
        if (!directory) Fail("a script has no exports");
        uint32_t x = FromRva(directory);
        uint32_t functions = FromRva(U32(d_, x + 28));
        auto function = [&](uint32_t i) { return U32(d_, functions + 4 * i) - text.va + at_; };
        for (uint32_t i = 0; i < U32(d_, x + 20); i++) entries.insert(function(i));

        uint32_t names = FromRva(U32(d_, x + 32));
        uint32_t ordinals = FromRva(U32(d_, x + 36));
        uint32_t fixup = 0;
        for (uint32_t i = 0; i < U32(d_, x + 24); i++)
            if (Name(d_, FromRva(U32(d_, names + 4 * i))) == "DLLFixupNames") fixup = function(U16(d_, ordinals + 2 * i));
        if (!fixup) Fail("a script has no DLLFixupNames");
        uint32_t q = FromGuest(fixup);
        // push ebp; mov ebp, esp; sub esp, 14h; mov [ebp-10h], slots; mov [ebp-8], text; mov [ebp-0Ch], offsets; ...
        // cmp ecx, [count]
        if (!Matches(q, {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x14, 0xC7, 0x45, 0xF0}) || !Matches(q + 13, {0xC7, 0x45, 0xF8}) ||
            !Matches(q + 20, {0xC7, 0x45, 0xF4}) || !Matches(q + 48, {0x3B, 0x0D}))
            Fail("a script's DLLFixupNames is not the known code");
        uint32_t slots = U32(d_, q + 9);
        uint32_t text_at = U32(d_, q + 16);
        uint32_t offsets = U32(d_, q + 23);
        uint32_t count = Read(U32(d_, q + 50));

        std::vector<uint32_t> target(kSlotsEnd);  // by the slot's offset, 0 where there is none
        for (uint32_t i = 0; i < count; i++) {
            std::string name = Name(d_, FromGuest(text_at + Read(offsets + 4 * i)));
            uint32_t slot = Read(slots + 4 * i);
            if (slot < at_ || slot >= at_ + kSlotsEnd || !Matches(FromGuest(slot), {0xCC, 0xCC, 0xCC, 0xCC, 0xCC}))
                Fail("a script's function slots are not where they should be");
            auto known = api.find(name);
            if (known == api.end()) totals.missing.insert(name);
            target[slot - at_] = known == api.end() ? kApiStub : known->second;
        }
        for (uint32_t o = kSlotsEnd; o + 4 < text.vsize; o++) {
            uint8_t op = d_[text.raw + o];
            if (op != 0xE8 && op != 0xE9) continue;  // call, jmp
            uint32_t next = at_ + o + kSlotSize;
            uint32_t slot = next + U32(d_, text.raw + o + 1) - at_;
            if (slot >= kSlotsEnd || !target[slot]) continue;
            Put32(d_, text.raw + o + 1, target[slot] - next);
            totals.calls++;
        }
    }

private:
    uint32_t FromRva(uint32_t rva) const {
        for (const Section& s : s_.sections)
            if (rva >= s.va && rva < s.va + s.rsize) return s.raw + rva - s.va;
        Fail("a script points outside its sections");
    }
    uint32_t FromGuest(uint32_t a) const {
        for (const Section& s : s_.sections)
            if (a >= s.placed && a < s.placed + s.rsize) return s.raw + a - s.placed;
        Fail("a script points outside its sections");
    }
    uint32_t Read(uint32_t guest) const { return U32(d_, FromGuest(guest)); }

    bool Matches(uint32_t at, std::initializer_list<uint8_t> code) const {
        return at + code.size() <= d_.size() && std::equal(code.begin(), code.end(), d_.begin() + at);
    }

    // the address at o is an operand of push, mov [reg], mov [reg+disp8] or mov [esp+disp8]
    bool Taken(uint32_t o) const {
        if (o < 4) return false;
        return d_[o - 1] == 0x68 || d_[o - 2] == 0xC7 || d_[o - 3] == 0xC7 || (d_[o - 4] == 0xC7 && d_[o - 3] == 0x44);
    }

    Bytes& d_;
    Script& s_;
    uint32_t at_;
    uint32_t size_ = 0;
};

// the copy of default.xbe that takes the scripts as sections
class Combined {
public:
    explicit Combined(const xbe::Image& game) : out_(game.file), base_(game.base), names_(game.base + game.header_size) {
        if (uint64_t(game.base) + game.image_size > kBase) Fail("default.xbe is another release of the game: it is too large");
        uint32_t first = U32(out_, 0x120) - base_;
        uint32_t data = ~0u;
        for (size_t i = 0; i < game.sections.size(); i++) data = std::min(data, game.sections[i].raw);
        rows_.assign(out_.begin() + first, out_.begin() + first + ptrdiff_t(kXbeSectionRow * game.sections.size()));
        // two section names after the header, with room to spare
        static constexpr char kNames[16] = {'S', 'C', 'R', 'I', 'P', 'T', 'C', 0, 'S', 'C', 'R', 'I', 'P', 'T', 'D', 0};
        uint32_t end = game.header_size;
        if (end + 24 > data || std::any_of(&out_[end], &out_[end] + 24, [](uint8_t b) { return b != 0; }))
            Fail("default.xbe has no room for the section names in its header");
        std::memcpy(&out_[end], kNames, sizeof(kNames));
        Put32(out_, 0x108, end + uint32_t(sizeof(kNames)));
    }

    void Add(const Script& script) {
        for (const Section& s : script.sections) {
            if (s.name == ".reloc" || !s.vsize) continue;
            bool code = s.name == ".text";
            uint32_t size = std::min(s.vsize, s.rsize);
            Align();
            uint32_t raw = uint32_t(out_.size());
            out_.insert(out_.end(), script.data.begin() + s.raw, script.data.begin() + s.raw + size);
            uint32_t flags = xbe::kPreload | (code ? xbe::kExecutable : xbe::kWritable);
            for (uint32_t v : {flags, s.placed, size, raw, size, names_ + (code ? 0 : 8)}) Append32(rows_, v);
            rows_.resize(rows_.size() + kXbeSectionRow - 24);
        }
    }

    const Bytes& Finish() {
        Align();
        Put32(out_, 0x120, base_ + uint32_t(out_.size()));
        Put32(out_, 0x11C, uint32_t(Sections()));
        out_.insert(out_.end(), rows_.begin(), rows_.end());
        return out_;
    }

    size_t Sections() const { return rows_.size() / kXbeSectionRow; }

private:
    void Align() { out_.resize((out_.size() + 15) & ~size_t(15)); }

    Bytes out_;
    Bytes rows_;  // section headers, all moved to the end
    uint32_t base_;
    uint32_t names_;  // address of SCRIPTC, SCRIPTD 8 bytes on
};

// an unchanged file keeps its time, and what was built from it stays current
void Write(const fs::path& path, const void* data, size_t size) {
    {
        std::ifstream f(path, std::ios::binary | std::ios::ate);
        if (f && size_t(f.tellg()) == size) {
            Bytes old(size);
            f.seekg(0);
            if (f.read(reinterpret_cast<char*>(old.data()), std::streamsize(size)) && !std::memcmp(old.data(), data, size)) return;
        }
    }
    std::ofstream f(path, std::ios::binary);
    f.write(static_cast<const char*>(data), std::streamsize(size));
    f.close();
    if (!f) Fail(path.string() + " cannot be written");
}
void Write(const fs::path& path, const std::string& text) { Write(path, text.data(), text.size()); }

void Run(const fs::path& from, const fs::path& out) {
    Game game(from);
    xbe::Image image;
    std::string error;
    if (!image.Parse(game.Load(kXbe), error)) Fail(std::string(kXbe) + ": " + error);
    std::map<std::string, uint32_t> api = ScriptApi(image);
    Combined combined(image);

    std::vector<std::string> files = game.List(kFolders[0]);
    if (files.size() < kLevelFiles)
        Fail(Format("%s\\%s\\%s has %zu of the game's %zu level files: copy the whole game again", kMedia[0], kMedia[1],
                    kFolders[0], files.size(), kLevelFiles));
    for (std::string& file : game.List(kFolders[1])) files.push_back(std::move(file));
    size_t copies;
    std::map<uint32_t, Script> scripts = FindScripts(game, files, copies);
    if (scripts.size() < kScripts || copies < kCopies)
        Fail(Format("the level files hold %zu of the game's %zu scripts in %zu of %zu places, some files are cut off or "
                    "changed: copy the whole game again", scripts.size(), kScripts, copies, kCopies));

    uint32_t at = kBase;
    std::string table;
    std::set<uint32_t> entries;
    Totals totals;
    for (auto& [time, script] : scripts) {
        try {
            Placed placed(script, at);
            placed.Relocate(entries, totals);
            placed.Link(api, entries, totals);
            combined.Add(script);
            table += Format("    {0x%08X, 0x%X, 0x%X},\n", time, at, placed.Size());
            at += (placed.Size() + kPage - 1) & ~(kPage - 1);
        } catch (const std::exception& e) {
            Fail(script.from + ": " + e.what() + Format(" (build time %08X)", time));
        }
    }

    fs::create_directories(out);
    const Bytes& file = combined.Finish();
    Write(out / kXbe, file.data(), file.size());
    std::string text = "# exports of the level scripts, written by tools/scripts/script_image.cpp\n[functions]\n";
    for (uint32_t a : entries) text += Format("\"0x%X\" = \"\"\n", a);
    Write(out / (std::string(kXbe) + ".entries.toml"), text);
    text = "// written by tools/scripts/script_image.cpp\n#pragma once\n#include <cstdint>\n"
           "struct ScriptSlot { uint32_t time, address, size; };\n";
    text += Format("inline constexpr uint32_t kScriptBase = 0x%X, kScriptEnd = 0x%X;\n", kBase, at);
    text += "inline constexpr ScriptSlot kScripts[] = {\n" + table + "};\n";
    Write(out / "script_table.h", text);

    std::printf("%zu scripts (%zu copies in %zu files) at 0x%X to 0x%X, %zu sections, %zu entry points, %zu by relocation, "
                "%zu calls linked\n", scripts.size(), copies, files.size(), kBase, at, combined.Sections(), entries.size(),
                totals.by_relocation, totals.calls);
    for (const std::string& name : totals.missing) std::printf("the game lacks the script function %s\n", name.c_str());
    if (scripts.size() > kScripts) std::printf("the game has %zu scripts, these files were changed\n", kScripts);
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: script_image <game folder or .iso> <out folder>\n");
        return 1;
    }
    try {
        Run(argv[1], argv[2]);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "script_image: %s\n", e.what());
        return 1;
    }
    return 0;
}
