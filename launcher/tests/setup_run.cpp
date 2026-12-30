// What the setup wizard does with a real copy of the game, run by hand:
//   setup_run <folder of an unpacked release> <.iso or folder> link|copy [renderer; else the recommended one]
#include <cstdio>
#include <cstring>

#include "core/game_source.h"
#include "core/pc_check.h"
#include "core/renderers.h"

using namespace ae;

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 4) return 2;
    fs::path dir = fs::absolute(argv[1]);
    std::string error;
    source::Check c = source::Examine(argv[2]);
    std::printf("copy: %d, %s\n", int(c.verdict), c.message.c_str());
    if (c.verdict != source::Verdict::Good) return 1;
    source::Progress progress;
    bool ok = !std::strcmp(argv[3], "copy") ? source::Copy(c, dir, progress, error) : source::Link(c, dir, error);
    std::printf("%s: %s %s\n", argv[3], ok ? "done" : "failed", error.c_str());
    if (!ok) return 1;

    pc::Pc pc = pc::Check(pc::AskWith(dir / "AlterEchoLauncher.exe"));
    const pc::Rule* best = pc::Recommend(pc);
    std::printf("%s\nrecommended: %s\n", pc::Summary(pc).c_str(), best ? renderers::Key(best->pick) : "none");
    renderers::Id id{};
    if (argc > 4 ? !renderers::FromKey(argv[4], id) : !best) return 1;
    if (argc == 4) id = best->pick;
    renderers::Set wanted{};
    wanted[size_t(id)] = true;
    ok = renderers::Apply(dir, wanted, id, error);
    std::printf("renderer %s: %s %s\n", renderers::Key(id), ok ? "installed" : "failed", error.c_str());
    return ok ? 0 : 1;
}
