// the log of a release build names files without their folders
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include "core/log.h"

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    logx::Init(argv[1], "test");
    LOGR("texture pack: %d images in %s", 849, "C:\\Users\\Some One\\Alter Echo (USA)\\hd_textures");
    LOGE("could not start %ls (%d)", L"\"D:\\My Games\\clang++.exe\" -o \"D:/My Games/a.obj\"", 2);
    LOGR("60 fps: 16:9, DirectX 12");
    logx::Flush();
    std::ifstream file(logx::Path());
    const std::string log{std::istreambuf_iterator<char>(file), {}};
    int bad = 0;
    for (const char* want : {"849 images in <folder>\\hd_textures\n", "\"<folder>\\clang++.exe\" -o \"<folder>/a.obj\" (2)\n",
                             "60 fps: 16:9, DirectX 12\n"})
        if (log.find(want) == std::string::npos) bad++, std::printf("missing: %s\n", want);
    for (const char* leak : {"Some One", "My Games", "Users"})
        if (log.find(leak) != std::string::npos) bad++, std::printf("still there: %s\n", leak);
    if (bad) std::printf("%s\n", log.c_str());
    return bad != 0;
}
