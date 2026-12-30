// The desktop icon from a real copy of the game, run by hand:
//   icon_run <exe dir or .iso> <folder>    draws it and writes AlterEcho.ico there
#include <windows.h>

#include <cstdio>

#include "core/game_icon.h"

using namespace ae;

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    fs::path from = fs::absolute(argv[1]);
    source::Check game = from.extension() == ".iso" ? source::Examine(from) : source::Current(from);
    uint64_t start = GetTickCount64();
    std::string error;
    bool made = icon::Make(game, argv[2], error);
    std::printf("%s in %.1f s, drawn: %d %s\n", made ? "made" : "failed", double(GetTickCount64() - start) / 1000, icon::Current(argv[2]), error.c_str());
    return made && error.empty() ? 0 : 1;
}
