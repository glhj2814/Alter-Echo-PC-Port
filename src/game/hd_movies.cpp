// Tells the renderer which movie frame the game has put into a texture, so it can draw the HD one instead
// (docs/hd_media.md), and the port's Bink timing which movies the game steps itself.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cwchar>
#include <vector>

#include "common/movie_key.h"
#include "gpu/movies.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "xdk/bink.h"
#include "xdk/hle.h"

namespace {

using kernel::R32;

constexpr uint32_t kFromMemory = 0x04000000;  // BinkOpen flag: the first argument is the file itself
constexpr uint32_t kLoopTo = 11;              // View Moves goes on at the 12th frame, 6A100
// in the Bink object
constexpr uint32_t kWidth = 0, kHeight = 4, kFrames = 8, kDecoded = 0x10;  // the last decoded frame, from 1

// an export (movie_export.cpp) draws nothing
bool Wanted() {
    static const bool exporting = std::wcsstr(GetCommandLineW(), L"--export-movie") != nullptr;
    return !exporting && gpu::movies::Installed();
}

}  // namespace

X86_EXTERN_FUNC(__imp__sub_0019B990);
// BinkOpen(name or file, flags)
X86_FUNC(sub_0019B990) {
    uint32_t source = R32(ctx.esp + 4), flags = R32(ctx.esp + 8);
    bool memory = flags & kFromMemory;
    uint64_t key = 0;
    if (source && Wanted()) {
        std::vector<uint8_t> start;
        if (memory) {
            key = MovieKey(kernel::HostPtr(source));
        } else if (kernel::ReadGameFile(kernel::ReadCString(source, 260), start, kMovieKeyBytes) &&
                   start.size() == kMovieKeyBytes) {
            key = MovieKey(start.data());
        }
    }
    __imp__sub_0019B990(ctx, base);
    uint32_t movie = ctx.eax;
    if (key && movie)
        gpu::movies::Opened(movie, key, R32(movie + kWidth), R32(movie + kHeight), R32(movie + kFrames), memory, kLoopTo);
}

X86_EXTERN_FUNC(__imp__sub_0019DBC0);
// BinkClose(bink)
X86_FUNC(sub_0019DBC0) {
    gpu::movies::Closed(R32(ctx.esp + 4));
    bink::SetStepped(R32(ctx.esp + 4), false);
    __imp__sub_0019DBC0(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_0019DA00);
// BinkGoto(bink, frame, flags): the View Moves screen
X86_FUNC(sub_0019DA00) {
    bink::SetStepped(R32(ctx.esp + 4), true);
    __imp__sub_0019DA00(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_0019C900);
// BinkCopyToBuffer(bink, target, pitch, height, x, y, flags)
X86_FUNC(sub_0019C900) {
    uint32_t movie = R32(ctx.esp + 4), target = R32(ctx.esp + 8), pitch = R32(ctx.esp + 12);
    bool whole = !R32(ctx.esp + 20) && !R32(ctx.esp + 24);
    __imp__sub_0019C900(ctx, base);
    if (!gpu::movies::Playing() || !movie || !whole) return;
    uint32_t frame = R32(movie + kDecoded);
    // the game locks its textures for write-combining; the renderer knows them by their address in the other view
    if (target >= mem::kWriteCombineBase) target = target - mem::kWriteCombineBase + mem::kContiguousBase;
    if (frame) gpu::movies::Copied(movie, frame - 1, target, pitch * R32(movie + kHeight));
}
