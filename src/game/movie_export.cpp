// Writes a movie's frames as pictures, for the launcher's HD movies. No window, sound, controller or game: the image
// starts as usual and the movie is decoded in place of its main().
//   AlterEcho.exe --instance 8 --export-movie <name.bik> <first frame> <frames, 0: all> <folder>
// Frames count from 0 and go to <folder>\000000.png... A game folder and a disc image both work. Standard output gets
//   movie <width> <height> <frames in all> <rate> <rate divisor>
//   frame <frames written>            now and then
//   done <frames written>             or: error <what>
// and the exit code is 0 only after "done". The console's hard disk is in <folder>\hdd, so no save is touched, and
// --instance keeps the log apart from the game's.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "game/movie_export.h"

#include <windows.h>
#include <shellapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "app/app.h"
#include "image_symbols.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

namespace dispatch {
uint32_t HostThunk(X86Func* fn);
}
// past the port's own BinkDoFrame and BinkNextFrame, which hold frames back to keep the movie's time
X86_EXTERN_FUNC(GUEST_ORIG(BinkDoFrame));
X86_EXTERN_FUNC(GUEST_ORIG(BinkNextFrame));

namespace {

namespace fs = std::filesystem;
using kernel::CallGuest;
using kernel::R32;
using Microsoft::WRL::ComPtr;

constexpr uint32_t kMemoryPools = 0x52F50;  // the first thing main() does
constexpr uint32_t kBinkOpen = 0x19B990, kBinkCopyToBuffer = 0x19C900, kBinkSetSoundTrack = 0x19B760, kBinkError = 0x548568;
constexpr uint32_t kFromMemory = 0x04000000, kSoundTracks = 0x4000;  // BinkOpen flags
constexpr uint32_t kSurface32 = 3, kCopyAll = 0x80000000;            // BinkCopyToBuffer flags

struct Job {
    std::string movie;
    uint32_t first = 0, count = 0;
    fs::path folder;
};
Job g_job;
bool g_asked = false;

void Say(const char* format, ...) {
    char line[512];
    va_list args;
    va_start(args, format);
    int n = std::vsnprintf(line, sizeof(line) - 1, format, args);
    va_end(args);
    n = std::clamp(n, 0, int(sizeof(line)) - 2);
    line[n++] = '\n';
    DWORD wrote;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line, DWORD(n), &wrote, nullptr);
}

bool SavePng(IWICImagingFactory* wic, const fs::path& path, const uint8_t* bgr, uint32_t w, uint32_t h) {
    ComPtr<IWICStream> file;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    return SUCCEEDED(wic->CreateStream(&file)) && SUCCEEDED(file->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
           SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
           SUCCEEDED(encoder->Initialize(file.Get(), WICBitmapEncoderNoCache)) &&
           SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
           SUCCEEDED(frame->SetSize(w, h)) && SUCCEEDED(frame->SetPixelFormat(&format)) && format == GUID_WICPixelFormat24bppBGR &&
           SUCCEEDED(frame->WritePixels(h, w * 3, w * 3 * h, const_cast<BYTE*>(bgr))) && SUCCEEDED(frame->Commit()) &&
           SUCCEEDED(encoder->Commit());
}

bool Export(X86Context& ctx) {
    std::vector<uint8_t> file;
    if (!kernel::ReadGameFile("D:\\ODB Data\\ODB MEDIA\\bik\\" + g_job.movie, file) || file.empty()) {
        Say("error %s could not be read", g_job.movie.c_str());
        return false;
    }
    uint32_t data = mem::AllocSystem(uint32_t(file.size()) + 64, 64);
    if (!data) {
        Say("error no memory for %zu bytes", file.size());
        return false;
    }
    std::memcpy(kernel::HostPtr(data), file.data(), file.size());
    std::vector<uint8_t>().swap(file);

    CallGuest(ctx, kBinkSetSoundTrack, {0, 0});
    uint32_t bink = CallGuest(ctx, kBinkOpen, {data, kFromMemory | kSoundTracks});
    if (!bink) {
        Say("error not a movie: %s", kernel::ReadCString(kBinkError, 200).c_str());
        return false;
    }
    uint32_t w = R32(bink), h = R32(bink + 4), frames = R32(bink + 8);
    Say("movie %u %u %u %u %u", w, h, frames, R32(bink + 0x14), R32(bink + 0x18));
    if (g_job.first >= frames) {
        Say("error the movie ends before frame %u", g_job.first);
        return false;
    }
    uint32_t end = g_job.count ? std::min<uint64_t>(uint64_t(g_job.first) + g_job.count, frames) : frames;
    uint32_t pitch = (w * 4 + 63) & ~63u, picture = mem::AllocSystem(pitch * h, 64);
    ComPtr<IWICImagingFactory> wic;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
    if (!picture || !wic) {
        Say("error no memory or no PNG encoder");
        return false;
    }
    const uint32_t decode = dispatch::HostThunk(GUEST_ORIG(BinkDoFrame)), next = dispatch::HostThunk(GUEST_ORIG(BinkNextFrame));
    std::vector<uint8_t> rows(size_t(w) * 3 * h);
    // each frame is made from the one before, so those ahead of the first are decoded too, at a thousand a second
    for (uint32_t n = 0; n < end; n++) {
        if (R32(bink + 0xC) != n + 1 || CallGuest(ctx, decode, {bink})) {
            Say("error frame %u could not be decoded", n);
            return false;
        }
        if (n >= g_job.first) {
            CallGuest(ctx, kBinkCopyToBuffer, {bink, picture, pitch, h, 0, 0, kSurface32 | kCopyAll});
            uint8_t* to = rows.data();
            for (uint32_t y = 0; y < h; y++) {
                const uint8_t* from = static_cast<const uint8_t*>(kernel::HostPtr(picture + y * pitch));
                for (uint32_t x = 0; x < w; x++, from += 4, to += 3) std::copy_n(from, 3, to);
            }
            wchar_t name[16];
            swprintf(name, 16, L"%06u.png", n);
            if (!SavePng(wic.Get(), g_job.folder / name, rows.data(), w, h)) {
                Say("error frame %u could not be written", n);
                return false;
            }
            if (uint32_t done = n + 1 - g_job.first; done % 30 == 0) Say("frame %u", done);
        }
        if (n + 1 < end) CallGuest(ctx, next, {bink});
    }
    Say("done %u", end - g_job.first);
    return true;
}

}  // namespace

namespace movieexport {

void RunIfAsked() {
    int n = 0;
    LPWSTR* all = CommandLineToArgvW(GetCommandLineW(), &n);
    int at = 1;
    while (at < n && std::wstring_view(all[at]) != L"--export-movie") at++;
    if (at >= n) {
        LocalFree(all);
        return;
    }
    std::wstring name = at + 4 < n ? all[at + 1] : L"";
    bool ok = !name.empty() && name.find_first_of(L"\\/:") == std::wstring::npos;
    for (wchar_t c : name) {
        ok &= c < 128;
        g_job.movie += char(c);
    }
    if (ok) {
        g_job.first = uint32_t(wcstoul(all[at + 2], nullptr, 10));
        g_job.count = uint32_t(wcstoul(all[at + 3], nullptr, 10));
        std::error_code ec;
        g_job.folder = fs::absolute(all[at + 4], ec);
        fs::create_directories(g_job.folder, ec);
        ok = fs::is_directory(g_job.folder, ec);
    }
    LocalFree(all);
    if (!ok) {
        Say("error use: --export-movie <name.bik> <first frame> <frames> <folder>");
        std::_Exit(2);
    }
    g_asked = true;
    // as wWinMain, without the window
    app::GameFiles game;
    if (!app::FindGame(game) || !app::PrepareGameCode(game) ||
        !kernel::Boot(std::move(game.xbe), IMAGE_XBE, game.dir.string(), (g_job.folder / "hdd").string())) {
        Say("error the game's code did not start");
        std::_Exit(1);
    }
    Sleep(INFINITE);  // main() below ends the process
}

}  // namespace movieexport

X86_EXTERN_FUNC(__imp__sub_00052E20);
// the game's main()
X86_FUNC(sub_00052E20) {
    if (!g_asked) return __imp__sub_00052E20(ctx, base);
    CallGuest(ctx, kMemoryPools, {});
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    kernel::Shutdown(Export(ctx) ? 0 : 1);
}
