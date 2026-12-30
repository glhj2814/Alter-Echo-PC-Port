// renderer_tests <folder ending in _work>: the check of the PC, the rules, and the installed renderers.
// --probe <what> is the process that asks a driver, as in the launcher; TEST_PROBE makes the Vulkan one crash or hang.
// --pc prints what is found on this PC.
#include <windows.h>

#include <chrono>
#include <set>

#include "check.h"
#include "core/pc_check.h"
#include "core/renderers.h"
#include "core/settings.h"
#include "core/updater.h"

using namespace ae;
using pc::Pc;
using renderers::Id;
using renderers::Set;
using renderers::State;

namespace {

fs::path g_work;

fs::path Fresh(const char* name) {
    fs::path p = g_work / name;
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p);
    return p;
}
void Put(const fs::path& p, const std::string& data) {
    fs::create_directories(p.parent_path());
    std::string error;
    if (!WriteFileAtomic(p, data, error)) std::printf("cannot write %s: %s\n", Utf8(p).c_str(), error.c_str());
}
std::string Read(const fs::path& p) {
    std::string s;
    return ReadFile(p, s) ? s : "<missing>";
}

// a PC from what its drivers would answer; an empty answer is a crash
Pc Made(const std::string& d3d11, const std::string& d3d12, const std::string& vulkan) {
    Pc p = pc::Check([&](const std::wstring& what, std::string& answer) {
        answer = what == L"d3d11" ? d3d11 : what == L"d3d12" ? d3d12 : vulkan;
        return !answer.empty();
    });
    p.windows = 10;
    p.build = 22631;
    p.wine = false;
    return p;
}
std::string Picked(const Pc& p) {
    const pc::Rule* r = pc::Recommend(p);
    return r ? std::string(r->id) + " " + renderers::Key(r->pick) : "none";
}
bool Can(const Pc& p, Id id) { return pc::Runs(p, id).runs; }

constexpr char kNone[] = "done\n";
constexpr char k3080[] = "card 4318 8710 10504634368 0 1 121 32.0.15.6000 NVIDIA GeForce RTX 3080\r\ndone\r\n";
constexpr char k3080d12[] = "d3d12 4318 8710 122 67\r\ndone\r\n";
constexpr char k3080vk[] = "vulkan 4318 8710 1 4 0 NVIDIA GeForce RTX 3080\t\r\ndone\r\n";

void RuleTests() {
    SECTION("the rules, on made-up PCs");
    Pc p = Made(k3080, k3080d12, k3080vk);
    CHECK(p.cards.size() == 1 && p.cards[0].name == "NVIDIA GeForce RTX 3080" && p.cards[0].d3d12 == 122 && p.cards[0].shader_model == 67);
    CHECK(p.vulkan.size() == 1 && p.vulkan[0].lacks.empty() && p.vulkan[0].minor == 4);
    CHECK(Picked(p) == "modern d3d12" && Can(p, Id::D3D11) && Can(p, Id::D3D12) && Can(p, Id::Vulkan));
    CHECK(pc::Summary(p).find("RTX 3080: 9.8 GB of its own memory, driver 32.0.15.6000, DirectX 12 level 12_2, Vulkan 1.4") != std::string::npos);
    CHECK(pc::Summary(p).find("Windows 11") != std::string::npos);
    p.wine = true;
    CHECK(Picked(p) == "wine vulkan");
    p.wine = false;
    p.windows = 6;
    CHECK(Picked(p) == "no-d3d12 d3d11" && pc::Runs(p, Id::D3D12).why_not.find("Windows 10") != std::string::npos);

    // a laptop: the game takes the fast card, whatever Windows lists first
    std::string intel = "card 32902 18000 134217728 1 1 121 31.0.101.3616 Intel(R) UHD Graphics 770\n";
    p = Made("card 4318 8710 8589934592 0 0 121 32.0.15.6000 NVIDIA GeForce RTX 4060 Laptop GPU\n" + intel + "done\n",
             "d3d12 4318 8710 122 67\nd3d12 32902 18000 121 66\ndone\n", kNone);
    CHECK(Picked(p) == "modern d3d12" && pc::Summary(p).find("4060 Laptop GPU (used for the game)") != std::string::npos);
    CHECK(!Can(p, Id::Vulkan) && pc::Runs(p, Id::Vulkan).why_not.find("Vulkan 1.3") != std::string::npos);

    // only the processor's graphics
    p = Made(intel + "done\n", "d3d12 32902 18000 121 66\ndone\n", "vulkan 32902 18000 1 3 0 Intel(R) UHD Graphics 770\t\ndone\n");
    CHECK(Picked(p) == "integrated d3d11" && Can(p, Id::Vulkan) && Can(p, Id::D3D12));
    CHECK(pc::Summary(p).find("part of the processor") != std::string::npos);

    // from before DirectX 12: feature level 11_0
    p = Made("card 4318 4485 4294967296 0 1 110 27.21.14.5671 NVIDIA GeForce GTX 770\ndone\n", "d3d12 4318 4485 110 51\ndone\n",
             "vulkan 4318 4485 1 2 0 NVIDIA GeForce GTX 770\tVulkan 1.3\ndone\n");
    CHECK(Picked(p) == "old-card d3d11" && Can(p, Id::D3D12) && !Can(p, Id::Vulkan));
    CHECK(pc::Runs(p, Id::Vulkan).why_not.find("GTX 770 or its driver lacks Vulkan 1.3") != std::string::npos);

    // little memory of its own
    p = Made("card 4318 7298 1041235968 0 1 121 31.0.15.3000 A 1 GB card\ndone\n", "d3d12 4318 7298 121 66\ndone\n", kNone);
    CHECK(Picked(p) == "little-memory d3d11");
    p = Made("card 4318 7298 2114977792 0 1 121 31.0.15.3000 NVIDIA GeForce GT 1030\ndone\n", "d3d12 4318 7298 121 66\ndone\n", kNone);
    CHECK(Picked(p) == "modern d3d12");

    // too old for all three
    p = Made("card 4318 1000 1073741824 0 1 101 9.18.13.4000 Old card\ndone\n", kNone, kNone);
    CHECK(Picked(p) == "none" && pc::Runs(p, Id::D3D11).why_not.find("11_0") != std::string::npos);
    // no card at all, as under a basic display driver
    p = Made(kNone, kNone, kNone);
    CHECK(Picked(p) == "none" && !Can(p, Id::D3D11) && pc::Summary(p).find("No graphics card") != std::string::npos);
    // a software Vulkan device does not count
    p = Made(kNone, kNone, "vulkan 65541 0 1 3 1 llvmpipe\t\ndone\n");
    CHECK(Picked(p) == "none" && !Can(p, Id::Vulkan));

    SECTION("drivers that crash");
    p = Made(k3080, k3080d12, "");
    CHECK(p.vk == pc::Asked::Failed && Picked(p) == "modern d3d12" && pc::Runs(p, Id::Vulkan).why_not.find("stopped working") != std::string::npos);
    p = Made(k3080, "", k3080vk);
    CHECK(Picked(p) == "no-d3d12 d3d11");
    p = Made(k3080, k3080d12, "vulkan 4318 8710 1 4 0 NVIDIA GeForce RTX 3080\t\n");  // cut off
    CHECK(!Can(p, Id::Vulkan));
    p = Made("", "", "");  // nothing is known: what runs nearly everywhere
    CHECK(Picked(p) == "no-d3d12 d3d11" && pc::Summary(p).find("could not be checked") != std::string::npos);
    p = Made("card x y\ncard\n\n\xff\xfe\ndone\n", "d3d12\ndone\n", "vulkan 1\ndone\n");
    CHECK(p.cards.empty() && p.vulkan.empty());

    SECTION("every rule has its evidence written down");
    std::string doc = Read(RENDERER_DOC);
    std::set<std::string> seen;
    for (const pc::Rule& r : pc::Rules()) {
        CHECK(doc.find("`" + std::string(r.id) + "`") != std::string::npos);
        CHECK(seen.insert(r.id).second && std::string(r.why).ends_with("."));
    }
}

void ProbeTests() {
    SECTION("asking this PC, each driver in a process of its own");
    wchar_t self[2048];
    GetModuleFileNameW(nullptr, self, 2048);
    pc::Ask ask = pc::AskWith(self);
    auto timed = [&] {
        auto t = std::chrono::steady_clock::now();
        Pc p = pc::Check(ask);
        std::printf("  %.1f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count());
        return p;
    };
    Pc p = timed();
    std::printf("%s\n  recommended: %s\n", pc::Summary(p).c_str(), Picked(p).c_str());
    CHECK(p.d3d11 == pc::Asked::Answered && p.d3d12 == pc::Asked::Answered && p.vk == pc::Asked::Answered && p.windows >= 10);
    SetEnvironmentVariableA("TEST_PROBE", "crash");
    p = timed();
    CHECK(p.vk == pc::Asked::Failed && p.d3d11 == pc::Asked::Answered && !Can(p, Id::Vulkan));
    SetEnvironmentVariableA("TEST_PROBE", nullptr);
    CHECK(pc::Check(pc::AskWith(L"C:\\no such program.exe")).d3d11 == pc::Asked::Failed);
}

void Store(const fs::path& dir, const std::string& version) {
    for (Id id : renderers::kAll) {
        std::string key = renderers::Key(id);
        Put(dir / "renderer_store" / key / ("AlterEcho_" + key + ".dll"), key + " " + version);
    }
    Put(dir / "renderer_store" / "vulkan" / "dxcompiler.dll", "compiler " + version);
}
std::string Dll(const fs::path& dir, Id id) {
    std::string key = renderers::Key(id);
    return Read(dir / "renderers" / key / ("AlterEcho_" + key + ".dll"));
}

void InstallTests() {
    SECTION("installing, changing, adding, removing");
    fs::path dir = Fresh("install");
    std::string error;
    Store(dir, "1");
    CHECK(renderers::Installed(dir) == Set{});
    CHECK(!renderers::Apply(dir, {}, Id::D3D12, error) && !error.empty() && !fs::exists(dir / "renderers"));
    Id first{};
    CHECK(!renderers::First(dir, first));
    CHECK(renderers::Apply(dir, {true, false, false}, Id::D3D12, error));
    CHECK(renderers::Installed(dir) == (Set{true, false, false}) && Dll(dir, Id::D3D12) == "d3d12 1");
    CHECK(renderers::First(dir, first) && first == Id::D3D12 && Read(dir / "renderers" / "default.txt") == "d3d12\n");
    // another in its place
    CHECK(renderers::Apply(dir, {false, false, true}, Id::Vulkan, error));
    CHECK(renderers::Installed(dir) == (Set{false, false, true}) && Read(dir / "renderers" / "vulkan" / "dxcompiler.dll") == "compiler 1");
    CHECK(renderers::First(dir, first) && first == Id::Vulkan && !fs::exists(dir / "renderers" / "d3d12"));
    // one more
    CHECK(renderers::Apply(dir, {false, true, true}, Id::D3D11, error) && renderers::Installed(dir) == (Set{false, true, true}));
    CHECK(renderers::First(dir, first) && first == Id::D3D11);
    // the last one stays
    CHECK(!renderers::Apply(dir, {false, false, false}, Id::D3D11, error) && renderers::Installed(dir) == (Set{false, true, true}));
    CHECK(renderers::Apply(dir, {false, true, false}, Id::D3D11, error) && renderers::Installed(dir) == (Set{false, true, false}));

    SECTION("damaged and missing files");
    Put(dir / "renderers" / "d3d11" / "AlterEcho_d3d11.dll", "d3d11 !");
    CHECK(renderers::Look(dir)[size_t(Id::D3D11)].state == State::Broken && renderers::Look(dir)[size_t(Id::Vulkan)].state == State::Missing);
    CHECK(renderers::Apply(dir, {false, true, false}, Id::D3D11, error) && Dll(dir, Id::D3D11) == "d3d11 1");
    CHECK(renderers::Look(dir)[size_t(Id::D3D11)].state == State::Ready);
    fs::remove(dir / "renderer_store" / "vulkan" / "AlterEcho_vulkan.dll");
    CHECK(!renderers::Look(dir)[size_t(Id::Vulkan)].stored);
    CHECK(!renderers::Apply(dir, {false, false, true}, Id::Vulkan, error) && error.find("Vulkan is missing") != std::string::npos);
    CHECK(renderers::Installed(dir) == (Set{false, true, false}) && renderers::First(dir, first) && first == Id::D3D11);
    Store(dir, "1");

    SECTION("a file in use: everything stays as it was");
    HANDLE held = CreateFileW((dir / "renderers" / "d3d11" / "AlterEcho_d3d11.dll").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(!renderers::Apply(dir, {true, false, false}, Id::D3D12, error) && error.find("Close the game") != std::string::npos);
    CHECK(renderers::Installed(dir) == (Set{false, true, false}) && Dll(dir, Id::D3D11) == "d3d11 1" && !fs::exists(dir / "renderers" / "changing"));
    CloseHandle(held);

    SECTION("a change that was cut off");
    fs::path r = dir / "renderers";
    fs::rename(r / "d3d11", r / "d3d11.old");
    fs::create_directories(r / "d3d12.new");
    Put(r / "changing", "");
    renderers::CleanUp(dir);
    CHECK(Dll(dir, Id::D3D11) == "d3d11 1" && !fs::exists(r / "d3d12.new") && !fs::exists(r / "changing") && !fs::exists(r / "d3d11.old"));
    fs::create_directories(r / "vulkan.old");  // only the last tidying was left
    renderers::CleanUp(dir);
    CHECK(renderers::Installed(dir) == (Set{false, true, false}) && !fs::exists(r / "vulkan.old"));

    SECTION("an install from before the renderers were apart");
    for (auto [text, want] : {std::pair{"renderer = \"vulkan\"\n", Set{false, false, true}}, {"direct3d = 11\n", Set{false, true, false}}, {"vsync = true\n", Set{}}}) {
        fs::path old = Fresh("old");
        Store(old, "2");
        Put(old / "dxcompiler.dll", "old");
        Put(old / "settings.toml", text);
        renderers::CleanUp(old);
        CHECK(renderers::Installed(old) == want && Read(old / "settings.toml") == text);
        CHECK(fs::exists(old / "dxcompiler.dll") == (want == Set{}));
    }
    fs::path empty = Fresh("empty");
    Store(empty, "2");
    renderers::CleanUp(empty);  // a first install: the player is asked
    CHECK(!fs::exists(empty / "renderers"));
}

void UpdateTests() {
    SECTION("an update brings the store and the installed ones, and keeps the choice");
    fs::path dir = Fresh("update"), next = dir / "next", game = dir / "game";
    std::string error;
    Store(game, "1");
    for (const char* f : {"AlterEcho.exe", "AlterEchoLauncher.exe"}) Put(game / f, "old"), Put(next / f, "new");
    CHECK(renderers::Apply(game, {false, true, true}, Id::Vulkan, error));
    Store(next, "2");
    Put(next / "renderers" / "default.txt", "overwritten!");
    fs::create_directories(game / "update");
    auto zip = [&] {
        wchar_t system[MAX_PATH];
        GetSystemDirectoryW(system, MAX_PATH);
        RunResult r;
        fs::path to = game / "update" / "update.zip";
        fs::create_directories(to.parent_path());
        fs::remove(to);
        CHECK(Run(fs::path(system) / "tar.exe", L"-a -cf " + QuoteArg(to.wstring()) + L" *", next, r, 60000) && r.code == 0);
        update::Release release;
        release.tag = "v9";
        release.sha256 = Sha256File(to);
        return release;
    };
    Work work;
    // one of them is in use: all of the old version comes back
    HANDLE held = CreateFileW((game / "renderers" / "vulkan" / "AlterEcho_vulkan.dll").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(!update::Install(zip(), game, work, error) && error.find("put back") != std::string::npos);
    CloseHandle(held);
    CHECK(Dll(game, Id::D3D11) == "d3d11 1" && Read(game / "renderer_store" / "d3d12" / "AlterEcho_d3d12.dll") == "d3d12 1" && Read(game / "AlterEcho.exe") == "old");
    update::CleanUp(game);
    CHECK(update::Install(zip(), game, work, error));
    CHECK(Dll(game, Id::D3D11) == "d3d11 2" && Dll(game, Id::Vulkan) == "vulkan 2" && Read(game / "renderers" / "vulkan" / "dxcompiler.dll") == "compiler 2");
    CHECK(Read(game / "renderer_store" / "d3d12" / "AlterEcho_d3d12.dll") == "d3d12 2");
    Id first{};
    CHECK(renderers::Installed(game) == (Set{false, true, true}) && renderers::First(game, first) && first == Id::Vulkan);
    for (Id id : {Id::D3D11, Id::Vulkan}) CHECK(renderers::Look(game)[size_t(id)].state == State::Ready);
}

}  // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    std::string word = argc > 1 ? argv[1] : "";
    if (word == "--probe" && argc == 3) {
        std::string what = argv[2];
        const char* trouble = std::getenv("TEST_PROBE");
        if (trouble && what == "vulkan") {
            SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
            std::puts("vulkan 4318 8710 1 4 0 A card\t");
            RaiseException(EXCEPTION_ACCESS_VIOLATION, EXCEPTION_NONCONTINUABLE, 0, nullptr);
        }
        return pc::Probe(Wide(what));
    }
    if (word == "--pc") {
        wchar_t self[2048];
        GetModuleFileNameW(nullptr, self, 2048);
        Pc p = pc::Check(pc::AskWith(self));
        std::printf("%s\nrecommended: %s\n", pc::Summary(p).c_str(), Picked(p).c_str());
        return 0;
    }
    if (!word.ends_with("_work")) return 2;
    g_work = fs::absolute(word);
    fs::create_directories(g_work);
    RuleTests();
    ProbeTests();
    InstallTests();
    UpdateTests();
    return Finish();
}
