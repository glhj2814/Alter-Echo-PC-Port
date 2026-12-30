// The HD textures from a real copy of the game, run by hand:
//   hd_run list <exe dir or .iso>          key, size, format, name, worth enlarging, of each texture
//   hd_run install <exe dir> <tool's url> [1440]  the whole install, the tool from a server on this PC
//   hd_run cancel <exe dir> <tool's url>   the same, cancelled while it upscales
//   hd_run remove <exe dir>
#include <windows.h>

#include <cstdio>
#include <thread>

#include "core/hd_textures.h"

using namespace ae;

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    std::string what = argc > 2 ? argv[1] : "", error;
    if (what.empty()) return 2;
    fs::path dir = fs::absolute(argv[2]);
    Work work;
    uint64_t start = GetTickCount64();
    if (what == "list") {
        hd::Textures found;
        if (!hd::ReadGame(dir.extension() == ".iso" ? source::Examine(dir) : source::Current(dir), found, work, error)) {
            std::puts(error.c_str());
            return 1;
        }
        for (auto& [key, t] : found) std::printf("%d %d %s %s\n", t.level, hd::Worth(hd::Decode(t)), hd::FileName(t).c_str(), t.name.c_str());
        return 0;
    }
    hd::HdTextures::Tool tool = hd::HdTextures::Official();
    if (argc > 3) tool.url = argv[3];
    hd::HdTextures hd(dir, tool);
    hd.Pick(argc > 4 && std::string(argv[4]) == "1440" ? 0 : 1);
    std::printf("installed: %d, %s\n", hd.Installed(), hd.Update().c_str());
    if (std::string why = hd.Blocker(); !why.empty()) std::printf("blocked: %s\n", why.c_str());
    std::atomic<bool> over{false};
    std::thread watch([&] {
        std::string last;
        for (int i = 0; !over; i++, Sleep(200)) {
            std::string now = work.Text();
            if (now != last || i % 50 == 0) std::printf("%6.1f s  %s %.0f%%\n", double(GetTickCount64() - start) / 1000, now.c_str(), work.Fraction() * 100);
            last = now;
            if (what == "cancel" && now.starts_with("Making") && work.Fraction() > 0.1) work.Cancel();
        }
    });
    bool ok = what != "remove" ? hd.Install(work, error) : hd.Remove(work, error);
    over = true;
    watch.join();
    std::printf("%6.1f s  %s %s, installed: %d\n", double(GetTickCount64() - start) / 1000, ok ? "done" : "failed:", error.c_str(), hd.Installed());
    return ok ? 0 : 1;
}
