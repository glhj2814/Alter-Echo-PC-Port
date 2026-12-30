// The HD movies. Alone with a work folder it runs by itself, on made-up movies. By hand, on a real copy of the game:
//   hd_movies_tests list <exe dir>
//   hd_movies_tests install <exe dir> <moves|films> <tool's url> [<frames of each>, 0: all] [<stop after so many>, 0: never] [<name>...]
//   hd_movies_tests remove <exe dir> <moves|films>
//   hd_movies_tests compare <mp4> <folder with the original frames> <picture.png>   frames, timing, likeness
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <thread>

#include "check.h"
#include "core/hd_movies.h"

using namespace ae;
using namespace ae::hdmovies;
using Microsoft::WRL::ComPtr;

namespace {

uint32_t Rgb(int r, int g, int b) {
    auto c = [](int v) { return uint32_t(std::clamp(v, 0, 255)); };
    return c(r) | c(g) << 8 | c(b) << 16 | 0xFF000000;
}

struct Shown {
    int64_t time = 0;
    bool key = false;
};
// decodes a file the way the game's renderer can: NV12, BT.709, 16 to 235
bool Decode(const fs::path& mp4, const std::function<void(size_t, const Shown&, const Picture&)>& use) {
    ComPtr<IMFSourceReader> reader;
    ComPtr<IMFMediaType> want, got;
    constexpr DWORD kStream = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    if (FAILED(MFCreateSourceReaderFromURL(mp4.c_str(), nullptr, &reader)) || FAILED(MFCreateMediaType(&want))) return false;
    want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    want->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    if (FAILED(reader->SetCurrentMediaType(kStream, nullptr, want.Get())) || FAILED(reader->GetCurrentMediaType(kStream, &got))) return false;
    UINT32 w = 0, h = 0;
    MFGetAttributeSize(got.Get(), MF_MT_FRAME_SIZE, &w, &h);
    for (size_t n = 0;;) {
        DWORD flags = 0;
        LONGLONG time = 0;
        ComPtr<IMFSample> sample;
        if (FAILED(reader->ReadSample(kStream, 0, nullptr, &flags, &time, &sample))) return false;
        if (sample) {
            ComPtr<IMFMediaBuffer> buffer;
            BYTE* p = nullptr;
            DWORD size = 0;
            sample->ConvertToContiguousBuffer(&buffer);
            if (FAILED(buffer->Lock(&p, nullptr, &size)) || size < w * h * 3 / 2) return false;
            Picture out{int(w), int(h), std::vector<uint32_t>(size_t(w) * h)};
            for (UINT32 y = 0; y < h; y++)
                for (UINT32 x = 0; x < w; x++) {
                    const BYTE* uv = p + size_t(w) * h + size_t(y / 2) * w + (x & ~1u);
                    double l = (p[size_t(y) * w + x] - 16) * 255.0 / 219, u = (uv[0] - 128) * 255.0 / 224, v = (uv[1] - 128) * 255.0 / 224;
                    double r = l + 1.5748 * v, b = l + 1.8556 * u, g = (l - 0.2126 * r - 0.0722 * b) / 0.7152;
                    out.px[size_t(y) * w + x] = Rgb(int(std::lround(r)), int(std::lround(g)), int(std::lround(b)));
                }
            buffer->Unlock();
            use(n++, {time, false}, out);
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) return true;
    }
}

// which frames stand alone, from the file as it is
std::vector<bool> KeyFrames(const fs::path& mp4) {
    std::vector<bool> out;
    ComPtr<IMFSourceReader> reader;
    ComPtr<IMFMediaType> type;
    constexpr DWORD kStream = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    if (FAILED(MFCreateSourceReaderFromURL(mp4.c_str(), nullptr, &reader)) || FAILED(reader->GetNativeMediaType(kStream, 0, &type)) ||
        FAILED(reader->SetCurrentMediaType(kStream, nullptr, type.Get())))
        return out;
    for (DWORD flags = 0; !(flags & MF_SOURCE_READERF_ENDOFSTREAM);) {
        ComPtr<IMFSample> sample;
        if (FAILED(reader->ReadSample(kStream, 0, nullptr, &flags, nullptr, &sample))) break;
        UINT32 key = 0;
        if (sample) sample->GetUINT32(MFSampleExtension_CleanPoint, &key), out.push_back(key != 0);
    }
    return out;
}

double Psnr(const Picture& a, const Picture& b) {
    double sum = 0;
    for (size_t i = 0; i < a.px.size(); i++)
        for (int c = 0; c < 24; c += 8) {
            double d = double(a.px[i] >> c & 255) - double(b.px[i] >> c & 255);
            sum += d * d;
        }
    return sum ? 10 * std::log10(255 * 255 * 3 * double(a.px.size()) / sum) : 99;
}

Picture Shrink(const Picture& p, int by) {
    Picture out{p.width / by, p.height / by, {}};
    for (int y = 0; y < out.height; y++)
        for (int x = 0; x < out.width; x++) {
            int sum[3] = {};
            for (int j = 0; j < by * by; j++)
                for (int c = 0; c < 3; c++) sum[c] += int(p.px[size_t(y * by + j / by) * p.width + x * by + j % by] >> (8 * c) & 255);
            out.px.push_back(Rgb(sum[0] / (by * by), sum[1] / (by * by), sum[2] / (by * by)));
        }
    return out;
}

Picture Large(const Picture& p, int by) {
    Picture out{p.width * by, p.height * by, {}};
    for (int y = 0; y < out.height; y++)
        for (int x = 0; x < out.width; x++) out.px.push_back(p.px[size_t(y / by) * p.width + x / by]);
    return out;
}

// a made-up movie's frame n: colours that change slowly and a bright block that moves one step a frame
Picture Frame(uint32_t n, int w, int h) {
    Picture p{w, h, {}};
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            bool block = x / 4 == int(n % uint32_t(w / 4)) && y / 4 == int(n / uint32_t(w / 4) % uint32_t(h / 4));
            p.px.push_back(block ? Rgb(250, 240, 230) : Rgb(40 + x, 60 + y, 90));
        }
    return p;
}
int FrameOf(const Picture& p, int by) {
    int best = -1, at = 0;
    for (int y = 0; y < p.height / (4 * by); y++)
        for (int x = 0; x < p.width / (4 * by); x++) {
            uint32_t c = p.px[size_t(y * 4 * by + 2 * by) * p.width + x * 4 * by + 2 * by];
            int sum = int(c & 255) + int(c >> 8 & 255) + int(c >> 16 & 255);
            if (sum > best) best = sum, at = y * (p.width / (4 * by)) + x;
        }
    return at;
}

std::string Header(uint32_t frames, uint32_t w, uint32_t h, uint32_t rate, uint32_t per, char salt) {
    std::string d(5000, salt);
    uint32_t head[] = {0x694B4942, 4992, frames, 100, frames, w, h, rate, per};
    std::memcpy(d.data(), head, sizeof(head));
    return d;
}

void Files(const fs::path& dir) {
    SECTION("the game's files");
    Movie m;
    std::string d = Header(83, 288, 160, 30, 1, 'a');
    CHECK(ReadHeader("a b_NTSC.bik", d, m) && m.frames == 83 && m.width == 288 && m.height == 160 && m.rate == 30 && m.per == 1);
    CHECK(Wanted(m) && Wanted({"INTRON.BIK"}) && Wanted({"TD_TUTOR.BIK"}) && Wanted({"ENDGAMEN.BIK"}));
    CHECK(!Wanted({"MAKE_OFN.BIK"}) && !Wanted({"make_ofn.bik"}) && !Wanted({"CREDITS.BIK"}) && !Wanted({"L2_MUS_N.BIK"}));
    CHECK(SetOf(m) == Set::Moves && Scale(m) == 4 && FileName(m).size() == 16 + 1 + 8 + 4 && FileName(m).ends_with("_a_b_NTSC.mp4"));
    CHECK(!ReadHeader("a.bik", d.substr(0, 4095), m) && !ReadHeader("a.bik", "BIKf" + d.substr(4), m));
    CHECK(!ReadHeader("a.bik", Header(83, 0, 160, 30, 1, 'a'), m) && !ReadHeader("a.bik", Header(83, 288, 160, 30, 0, 'a'), m));
    CHECK(!ReadHeader("a.bik", Header(0, 288, 160, 30, 1, 'a'), m) && !ReadHeader("a.bik", Header(83, 70000, 160, 30, 1, 'a'), m));
    fs::path bik = dir / "game" / "ODB Data" / "ODB MEDIA" / "bik";
    fs::create_directories(bik);
    std::string error;
    WriteFileAtomic(bik / "one.bik", d, error);
    WriteFileAtomic(bik / "same.BIK", d, error);
    WriteFileAtomic(bik / "film.BIK", Header(300, 640, 480, 2997, 100, 'b'), error);
    WriteFileAtomic(bik / "broken.bik", "BIKi", error);
    source::Check good;
    good.verdict = source::Verdict::Good;
    good.path = dir / "game";
    std::vector<Movie> found;
    Work work;
    CHECK(ReadGame(good, found, work, error) && found.size() == 2);
    good.path = dir;
    found.clear();
    CHECK(!ReadGame(good, found, work, error) && !error.empty());
}

bool WriteMovie(const fs::path& to, uint32_t first, uint32_t count, uint32_t rate, uint32_t per, std::string& error) {
    Writer w;
    if (!w.Open(to, 128, 128, rate, per, error)) return false;
    for (uint32_t n = 0; n < count; n++)
        if (!w.Add(Large(Frame(first + n, 64, 64), 2), error)) return false;
    return w.Finish(error);
}

void Mp4(const fs::path& dir) {
    SECTION("MP4 files");
    std::string error;
    CHECK(WriteMovie(dir / "a.mp4", 0, 50, 2997, 100, error));
    CHECK(WriteMovie(dir / "b.mp4", 50, 50, 2997, 100, error));
    CHECK(WriteMovie(dir / "c.mp4", 100, 1, 2997, 100, error));
    if (!error.empty()) std::printf("  %s\n", error.c_str());
    Clip c;
    CHECK(ReadClip(dir / "a.mp4", c) && c.frames == 50 && c.width == 128 && c.height == 128);
    CHECK(ReadClip(dir / "c.mp4", c) && c.frames == 1);
    CHECK(Join({dir / "a.mp4", dir / "b.mp4", dir / "c.mp4"}, dir / "all.mp4", 2997, 100, error));
    if (!error.empty()) std::printf("  %s\n", error.c_str());
    CHECK(ReadClip(dir / "all.mp4", c) && c.frames == 101);
    size_t frames = 0, wrong = 0, late = 0;
    double worst = 99;
    CHECK(Decode(dir / "all.mp4", [&](size_t n, const Shown& s, const Picture& p) {
        frames++;
        wrong += FrameOf(p, 2) != int(n);
        // the rule in docs/hd_media.md
        late += std::llround(double(s.time) * 2997 / (100 * 1e7)) != int64_t(n);
        worst = std::min(worst, Psnr(p, Large(Frame(uint32_t(n), 64, 64), 2)));
    }));
    std::printf("  %zu frames, %zu wrong, %zu at another time, worst likeness %.1f dB\n", frames, wrong, late, worst);
    CHECK(frames == 101 && !wrong && !late && worst > 28);
    std::vector<bool> keys = KeyFrames(dir / "all.mp4");
    size_t gap = 0, longest = 0;
    for (bool k : keys) gap = k ? 1 : gap + 1, longest = std::max(longest, gap);
    std::printf("  a frame that stands alone at least every %zu\n", longest);
    CHECK(keys.size() == 101 && keys[0] && keys[50] && keys[100] && longest <= kKeyFrames);

    std::string bytes;
    ReadFile(dir / "a.mp4", bytes);
    WriteFileAtomic(dir / "cut.mp4", bytes.substr(0, bytes.size() / 2), error);
    WriteFileAtomic(dir / "no.mp4", "", error);
    CHECK((!ReadClip(dir / "cut.mp4", c) || c.frames < 50) && !ReadClip(dir / "no.mp4", c) && !ReadClip(dir / "missing.mp4", c));
    CHECK(!Join({dir / "a.mp4", dir / "no.mp4"}, dir / "bad.mp4", 2997, 100, error) && !error.empty());
}

size_t Count(const fs::path& dir) {
    std::error_code ec;
    size_t n = 0;
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) n += it->is_regular_file(ec);
    return n;
}

void Installing(const fs::path& dir) {
    SECTION("install, stop, go on, remove");
    fs::create_directories(dir);
    std::vector<Movie> game = {{"one.bik", 0x1111, 64, 64, 50, 30, 1}, {"two.bik", 0x2222, 64, 64, 20, 2997, 100}, {"film.bik", 0x3333, 640, 64, 5, 30, 1}};
    struct {
        uint32_t written = 0;       // frames the game was asked for
        uint32_t stop_after = 0;    // cancel then
        bool missing = false, black = false, fail = false;
        Work* work = nullptr;
    } t;
    Parts parts;
    parts.batch = 16;
    parts.reader = [&](std::vector<Movie>& out, Work&, std::string&) { return out = game, true; };
    parts.exporter = [&](const Movie& m, uint32_t first, uint32_t count, const fs::path& to, Work& work, std::string& error) {
        if (t.fail) return error = "no", false;
        fs::create_directories(to / "hdd" / "E");
        for (uint32_t n = first; n < first + count; n++) {
            char name[16];
            std::snprintf(name, sizeof(name), "%06u.png", n);
            if (t.missing && n == first + 3) continue;
            if (!hd::SavePng(to / name, Frame(n, m.width, m.height))) return false;
            if (++t.written == t.stop_after) work.Cancel();
        }
        return !work.Cancelled();
    };
    parts.upscaler = [&](int scale) -> hd::Upscaler {
        return [&, scale](const fs::path& in, const fs::path& out, Work&, const std::function<void(size_t)>& done, std::string&) {
            size_t n = 0;
            for (auto& e : fs::directory_iterator(in)) {
                Picture p;
                if (!hd::LoadPng(e.path(), p)) return false;  // the exporter's hdd folder has to be gone
                p = Large(p, scale);
                if (t.black) p.px.assign(p.px.size(), 0xFF000000);
                hd::SavePng(out / e.path().filename(), p);
                done(++n);
            }
            return true;
        };
    };
    auto install = [&](Set set, std::string& error) {
        HdMovies hd(dir, set, parts);
        Work work;
        error.clear();
        t.written = 0;
        return hd.Install(work, error);
    };
    std::string error;
    HdMovies moves(dir, Set::Moves, parts), films(dir, Set::Films, parts);
    CHECK(!moves.Installed() && moves.Blocker().empty() && moves.Name() != films.Name());

    t.fail = true;
    CHECK(!install(Set::Moves, error) && error == "no" && !fs::exists(dir / "movies"));
    t.fail = false;
    t.missing = true;
    CHECK(!install(Set::Moves, error) && error.find("every frame") != std::string::npos && !fs::exists(dir / "movies"));
    t.missing = false;
    t.black = true;
    CHECK(!install(Set::Moves, error) && error.find("broken") != std::string::npos && !fs::exists(dir / "movies"));
    t.black = false;
    t.stop_after = 5;
    CHECK(!install(Set::Moves, error) && error == "Stopped." && !fs::exists(dir / "movies"));

    // stopped in the third batch: two stay
    t.stop_after = 40;
    CHECK(!install(Set::Moves, error) && error == "Stopped." && !moves.Installed());
    CHECK(Count(moves.WorkFolder()) == 3 && !fs::exists(moves.WorkFolder() / "batch"));
    CHECK(moves.Description().find("stopped before") != std::string::npos);
    // a half written piece is made again
    fs::path piece = moves.WorkFolder() / "parts" / "0000000000001111" / "000016.mp4";
    std::string bytes;
    CHECK(ReadFile(piece, bytes) && WriteFileAtomic(piece, bytes.substr(0, bytes.size() / 2), error));
    t.stop_after = 0;
    CHECK(install(Set::Moves, error));
    if (!error.empty()) std::printf("  %s\n", error.c_str());
    CHECK(t.written == 50 - 16 + 20 && moves.Installed() && !films.Installed());
    CHECK(!fs::exists(moves.WorkFolder()) && Count(dir / "movies") == 3);
    fs::path one = moves.Folder() / "0000000000001111_one.mp4";
    Clip c;
    CHECK(ReadClip(one, c) && c.frames == 50 && c.width == 256 && c.height == 256);
    size_t wrong = 0;
    CHECK(Decode(one, [&](size_t n, const Shown&, const Picture& p) { wrong += FrameOf(p, 4) != int(n); }) && !wrong);
    std::string list;
    CHECK(ReadFile(moves.Folder() / "manifest.txt", list) && list.starts_with("Alter Echo HD movies 1\n0000000000001111 50 256 256 30 1 "));
    CHECK(list.find("\n0000000000002222 20 256 256 2997 100 ") != std::string::npos);

    CHECK(!install(Set::Moves, error) && error.find("already") != std::string::npos && moves.Installed());
    CHECK(install(Set::Films, error) && films.Installed() && ReadClip(films.Folder() / "0000000000003333_film.mp4", c) && c.width == 2560);
    CHECK(films.Update().empty() && moves.Update().empty());
    CHECK(!install(Set::Films, error) && error.find("already") != std::string::npos);

    // films of the first size give way to new ones, but only when nothing of the player's is among them
    Work gone;
    CHECK(films.Remove(gone, error) && !fs::exists(films.Folder()));
    const std::string old = "0000000000003333_film.mp4";
    fs::create_directories(films.Folder());
    WriteFileAtomic(films.Folder() / old, "an old film", error);
    WriteFileAtomic(films.Folder() / "manifest.txt", "Alter Echo HD movies 1\n0000000000003333 5 1280 128 30 1 11 " + old + "\n", error);
    CHECK(films.Installed() && !films.Update().empty());
    WriteFileAtomic(films.Folder() / "mine.txt", "x", error);
    CHECK(!install(Set::Films, error) && error.find("mine.txt") != std::string::npos && films.Installed());
    fs::remove(films.Folder() / "mine.txt");
    t.fail = true;
    CHECK(!install(Set::Films, error) && films.Installed() && !films.Update().empty() && ReadFile(films.Folder() / old, bytes) && bytes == "an old film");
    t.fail = false;
    CHECK(install(Set::Films, error) && films.Installed() && films.Update().empty() && ReadClip(films.Folder() / old, c) && c.width == 2560);

    // the player's own files stay
    WriteFileAtomic(moves.Folder() / "mine.txt", "x", error);
    WriteFileAtomic(moves.Folder() / "0000000000002222_two.mp4", "mine", error);
    Work work;
    CHECK(moves.Remove(work, error) && !moves.Installed() && films.Installed() && Count(moves.Folder()) == 2);
    CHECK(!moves.Remove(work, error));
    CHECK(films.Remove(work, error) && !fs::exists(films.Folder()));
}

int Install(int argc, char** argv) {
    fs::path dir = fs::absolute(argv[2]);
    Set set = std::string(argv[3]) == "films" ? Set::Films : Set::Moves;
    hd::HdTextures::Tool tool = hd::HdTextures::Official();
    if (argc > 4) tool.url = argv[4];
    Parts parts;
    if (argc > 5) parts.max_frames = uint32_t(std::atoi(argv[5]));
    uint64_t stop = argc > 6 ? uint64_t(std::atoi(argv[6])) : 0;
    std::vector<std::string> names(argv + std::min(argc, 7), argv + argc);
    if (!names.empty()) parts.want = [&](const Movie& m) { return std::find(names.begin(), names.end(), m.file) != names.end(); };
    HdMovies hd(dir, set, parts, tool);
    std::printf("%s\n", hd.Description().c_str());
    std::string error = hd.Blocker();
    if (!error.empty()) return std::printf("blocked: %s\n", error.c_str()), 1;
    Work work;
    std::atomic<bool> over{false};
    uint64_t start = GetTickCount64();
    std::thread watch([&] {
        std::string last;
        for (int i = 0; !over; i++, Sleep(100)) {
            std::string now = work.Text();
            if (now != last || i % 100 == 0) std::printf("%6.1f s  %s %llu of %llu\n", double(GetTickCount64() - start) / 1000, now.c_str(), work.Done(), work.Total());
            last = now;
            if (stop && now.starts_with("Making") && work.Done() >= stop) work.Cancel();
        }
    });
    bool ok = hd.Install(work, error);
    over = true;
    watch.join();
    std::printf("%6.1f s  %s %s, installed: %d\n", double(GetTickCount64() - start) / 1000, ok ? "done" : "not done:", error.c_str(), hd.Installed());
    return ok ? 0 : 1;
}

int Compare(const fs::path& mp4, const fs::path& originals, const fs::path& picture) {
    Media media;
    Clip c;
    if (!ReadClip(mp4, c)) return std::puts("not readable"), 1;
    std::vector<double> like, before_it, times;
    Picture last;
    uint64_t start = GetTickCount64();
    bool ok = Decode(mp4, [&](size_t n, const Shown& s, const Picture& p) {
        char name[16];
        std::snprintf(name, sizeof(name), "%06zu.png", n);
        times.push_back(double(s.time) / 1e7);
        Picture original;
        if (!hd::LoadPng(originals / name, original)) return;
        int by = p.width / original.width;
        Picture shrunk = Shrink(p, by);
        like.push_back(Psnr(shrunk, original));
        if (!last.px.empty()) before_it.push_back(Psnr(shrunk, last));
        if (n == c.frames / 2) {
            Picture side = Large(original, by);
            Picture both{p.width * 2, p.height, {}};
            for (int y = 0; y < p.height; y++) {
                both.px.insert(both.px.end(), side.px.begin() + ptrdiff_t(y) * p.width, side.px.begin() + ptrdiff_t(y + 1) * p.width);
                both.px.insert(both.px.end(), p.px.begin() + ptrdiff_t(y) * p.width, p.px.begin() + ptrdiff_t(y + 1) * p.width);
            }
            hd::SavePng(picture, both);
        }
        last = std::move(original);
    });
    auto mean = [](const std::vector<double>& v) {
        double sum = 0;
        for (double x : v) sum += x;
        return v.empty() ? 0 : sum / double(v.size());
    };
    std::vector<bool> keys = KeyFrames(mp4);
    double step = times.size() > 1 ? (times.back() - times[0]) / double(times.size() - 1) : 0, off = 0;
    for (size_t i = 0; i < times.size(); i++) off = std::max(off, std::fabs(times[i] - double(i) * step));
    std::error_code ec;
    double seconds = double(times.size()) * step;
    std::printf("%s: %dx%d, %u frames, %zu decoded in %.1f s, %zu compared\n", mp4.filename().string().c_str(), c.width, c.height, c.frames, times.size(),
                double(GetTickCount64() - start) / 1000, like.size());
    std::printf("  first at %.4f s, %.4f frames a second, none further than %.2f ms from its place, %zu stand alone\n", times.empty() ? 0 : times[0],
                step ? 1 / step : 0, off * 1000, size_t(std::count(keys.begin(), keys.end(), true)));
    std::printf("  shrunk against the original: mean %.1f dB, worst %.1f dB; against the one before: mean %.1f dB; %.1f Mbit/s\n", mean(like),
                like.empty() ? 0 : *std::min_element(like.begin(), like.end()), mean(before_it), double(fs::file_size(mp4, ec)) * 8 / seconds / 1e6);
    return ok ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    std::string what = argc > 2 ? argv[1] : "";
    if (what == "install" && argc > 3) return Install(argc, argv);
    if (what == "compare" && argc > 4) return Compare(argv[2], argv[3], argv[4]);
    if (what == "remove" && argc > 3) {
        HdMovies hd(fs::absolute(argv[2]), std::string(argv[3]) == "films" ? Set::Films : Set::Moves);
        Work work;
        std::string error;
        bool ok = hd.Remove(work, error);
        std::printf("%s %s\n", ok ? "removed" : "failed:", error.c_str());
        return !ok;
    }
    if (what == "list") {
        std::vector<Movie> all;
        Work work;
        std::string error;
        if (!ReadGame(source::Current(fs::absolute(argv[2])), all, work, error)) return std::puts(error.c_str()), 1;
        for (const Movie& m : all) std::printf("%d %s %dx%d %u at %u/%u\n", int(SetOf(m)), FileName(m).c_str(), m.width, m.height, m.frames, m.rate, m.per);
        return 0;
    }
    if (argc != 2) return 2;
    fs::path dir = fs::absolute(argv[1]);
    std::error_code ec;
    if (fs::exists(dir, ec) && !fs::is_empty(dir, ec) && !fs::exists(dir / "hd_movies_tests", ec)) return std::puts("the work folder has files of others"), 2;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "hd_movies_tests");
    Media media;
    CHECK(media.Ready());
    Files(dir);
    Mp4(dir);
    Installing(dir / "port");
    return Finish();
}
