// The updater with a real release, from a server on this PC, run by hand:
//   update_run <game folder> <server, http://127.0.0.1:port> <current version>
#include <cstdio>

#include "core/updater.h"

using namespace ae;

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc != 4) return 2;
    fs::path dir = fs::absolute(argv[1]);
    LauncherConfig c;
    c.update_api = argv[2];
    c.update_repo = "test/test";
    c.update_asset = "AlterEcho.zip";
    update::Release r;
    std::string error;
    update::Found found = update::Check(c, argv[3], r, error);
    std::printf("check %d, %s, %llu bytes %s %s\n", int(found), r.tag.c_str(), static_cast<unsigned long long>(r.zip_bytes), r.problem.c_str(), error.c_str());
    if (found != update::Found::Newer) return 1;
    Work work;
    if (!update::Fetch(r, dir, work, error) || !update::Install(r, dir, work, error)) {
        std::printf("failed: %s\n", error.c_str());
        return 1;
    }
    update::CleanUp(dir);
    std::printf("installed %s\n", r.tag.c_str());
    return 0;
}
