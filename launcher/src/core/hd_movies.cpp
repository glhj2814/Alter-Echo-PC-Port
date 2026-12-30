#include "core/hd_movies.h"

#include <windows.h>
#include <codecapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>
#include <string_view>

#include "../../../src/common/movie_key.h"
#include "core/download.h"
#include "core/launch.h"
#include "kernel/disc.h"

namespace ae::hdmovies {

namespace {

using Microsoft::WRL::ComPtr;

constexpr char kFolder[] = "ODB Data\\ODB MEDIA\\bik";
constexpr char kManifest[] = "manifest.txt";
constexpr char kManifestHead[] = "Alter Echo HD movies 1";
// of unfinished pieces: another number starts them over. Change it with the size, quality or model
constexpr char kMovesHead[] = "Alter Echo HD movies in the making 1", kFilmsHead[] = "Alter Echo HD movies in the making 2";
constexpr uint32_t kBatch = 240, kFilmBatch = 120;  // frames written as pictures at a time, at most 7 MB each
constexpr uint64_t kRoom = 1200ull << 20;  // free space beside the movies: the pictures of one batch and the tool
constexpr int kOldFilms = 1600;  // films as wide as this or less are of the first size, 1280 or 1440
constexpr uint32_t kQuality = 80;          // of 100
constexpr double kBitsAPixel = 0.5;        // about twice what the tried ones took, for the space asked for

// the functions of mfplat.dll and mfreadwrite.dll used here
struct Mf {
    decltype(&MFStartup) startup = nullptr;
    decltype(&MFShutdown) shutdown = nullptr;
    decltype(&MFCreateMediaType) media_type = nullptr;
    decltype(&MFCreateAttributes) attributes = nullptr;
    decltype(&MFCreateSample) sample = nullptr;
    decltype(&MFCreateMemoryBuffer) buffer = nullptr;
    decltype(&MFCreateSinkWriterFromURL) writer = nullptr;
    decltype(&MFCreateSourceReaderFromURL) reader = nullptr;
    bool ok = false;

    Mf() {
        HMODULE plat = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        HMODULE rw = LoadLibraryExW(L"mfreadwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        auto get = [&](HMODULE from, const char* name, auto& to) {
            to = from ? reinterpret_cast<std::remove_reference_t<decltype(to)>>(GetProcAddress(from, name)) : nullptr;
            return to != nullptr;
        };
        ok = get(plat, "MFStartup", startup) && get(plat, "MFShutdown", shutdown) && get(plat, "MFCreateMediaType", media_type) &&
             get(plat, "MFCreateAttributes", attributes) && get(plat, "MFCreateSample", sample) &&
             get(plat, "MFCreateMemoryBuffer", buffer) && get(rw, "MFCreateSinkWriterFromURL", writer) &&
             get(rw, "MFCreateSourceReaderFromURL", reader);
    }
};
const Mf& Functions() {
    static const Mf mf;
    return mf;
}

int64_t TimeOf(uint64_t frame, uint32_t rate, uint32_t per) { return int64_t(frame * per * 10000000 / rate); }

bool Stopped(Work& work, std::string& error) {
    if (work.Cancelled()) error = "Stopped.";
    return work.Cancelled();
}

std::string KeyText(uint64_t key) {
    char text[17];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(key));
    return text;
}

fs::path Numbered(uint32_t frame, const char* extension) {
    char name[24];
    std::snprintf(name, sizeof(name), "%06u%s", frame, extension);
    return name;
}

uint32_t FramesOf(const Movie& m, uint32_t limit) { return limit ? std::min(limit, m.frames) : m.frames; }
uint64_t BytesOf(const Movie& m, uint32_t frames) {
    return uint64_t(double(frames) * m.width * m.height * Scale(m) * Scale(m) * kBitsAPixel / 8);
}

// the 4:2:0 layout video encoders take, BT.709 colours from 16 to 235
void ToNv12(const Picture& p, uint8_t* out) {
    int w = p.width, h = p.height;
    uint8_t* colour = out + size_t(w) * h;
    auto luma = [](float r, float g, float b) { return 0.2126f * r + 0.7152f * g + 0.0722f * b; };
    for (int y = 0; y < h; y += 2)
        for (int x = 0; x < w; x += 2) {
            float r = 0, g = 0, b = 0;
            for (int k = 0; k < 4; k++) {
                size_t at = size_t(y + k / 2) * w + x + k % 2;
                uint32_t c = p.px[at];
                float cr = float(c & 255), cg = float(c >> 8 & 255), cb = float(c >> 16 & 255);
                out[at] = uint8_t(16.5f + luma(cr, cg, cb) * 219 / 255);
                r += cr / 4;
                g += cg / 4;
                b += cb / 4;
            }
            float l = luma(r, g, b);
            uint8_t* to = colour + size_t(y / 2) * w + x;
            to[0] = uint8_t(std::clamp(128.5f + (b - l) / 1.8556f * 224 / 255, 16.0f, 240.0f));
            to[1] = uint8_t(std::clamp(128.5f + (r - l) / 1.5748f * 224 / 255, 16.0f, 240.0f));
        }
}

// how far the enlarged picture, shrunk again, is from the original, 0 to 255
float Difference(const Picture& before, const Picture& after, int scale) {
    double sum = 0;
    for (int y = 0; y < before.height; y++)
        for (int x = 0; x < before.width; x++) {
            uint32_t total[3] = {}, c = before.px[size_t(y) * before.width + x];
            for (int j = 0; j < scale; j++)
                for (int i = 0; i < scale; i++) {
                    uint32_t v = after.px[size_t(y * scale + j) * after.width + size_t(x) * scale + i];
                    for (int k = 0; k < 3; k++) total[k] += v >> (8 * k) & 255;
                }
            for (int k = 0; k < 3; k++) sum += std::abs(double(total[k]) / (scale * scale) - double(c >> (8 * k) & 255));
        }
    return float(sum / (double(before.width) * before.height * 3));
}

struct Entry {
    uint64_t bytes = 0;
    int width = 0;
    std::string name;
};
bool ReadManifest(const fs::path& folder, std::vector<Entry>& files) {
    std::string text, line;
    if (!ReadFile(folder / kManifest, text)) return false;
    std::istringstream lines(text);
    if (!std::getline(lines, line) || line != kManifestHead) return false;
    while (std::getline(lines, line)) {
        std::istringstream words(line);
        std::string key, frames, height, rate, per;
        Entry e;
        // only names this launcher gives: the file must not lead anywhere else
        if (words >> key >> frames >> e.width >> height >> rate >> per >> e.bytes >> e.name && key.size() == 16 &&
            e.name.starts_with(key + "_") && e.name.find_first_of("\\/:") == std::string::npos)
            files.push_back(e);
    }
    return !files.empty();
}

ComPtr<IMFMediaType> VideoType(const GUID& format, int w, int h, uint32_t rate, uint32_t per) {
    ComPtr<IMFMediaType> t;
    if (FAILED(Functions().media_type(&t))) return nullptr;
    t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    t->SetGUID(MF_MT_SUBTYPE, format);
    t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    MFSetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, UINT32(w), UINT32(h));
    MFSetAttributeRatio(t.Get(), MF_MT_FRAME_RATE, rate, per);
    MFSetAttributeRatio(t.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    t->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
    t->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
    t->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
    t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
    return t;
}

bool Failed(HRESULT hr, const char* what, std::string& error) {
    if (SUCCEEDED(hr)) return false;
    error = std::string("Windows could not ") + what + ": " + LastErrorText(uint32_t(hr));
    return true;
}

constexpr DWORD kVideo = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);

ComPtr<IMFSourceReader> OpenClip(const fs::path& mp4, ComPtr<IMFMediaType>& type) {
    ComPtr<IMFSourceReader> reader;
    if (!Functions().ok || FAILED(Functions().reader(mp4.c_str(), nullptr, &reader)) ||
        FAILED(reader->GetNativeMediaType(kVideo, 0, &type)) || FAILED(reader->SetCurrentMediaType(kVideo, nullptr, type.Get())))
        return nullptr;
    return reader;
}

// each compressed frame of a file; false when it is broken or use says so
bool EachSample(IMFSourceReader* reader, const std::function<bool(IMFSample*)>& use) {
    for (;;) {
        DWORD flags = 0;
        LONGLONG time = 0;
        ComPtr<IMFSample> sample;
        if (FAILED(reader->ReadSample(kVideo, 0, nullptr, &flags, &time, &sample)) || (flags & MF_SOURCE_READERF_ERROR)) return false;
        if (sample && !use(sample.Get())) return false;
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) return true;
    }
}

}  // namespace

// ---- the game's movies

Set SetOf(const Movie& m) { return m.width <= 320 ? Set::Moves : Set::Films; }
// The films from Extras stay as they are: the making-ofs, trailers, music videos and credits (the user's choice)
bool Wanted(const Movie& m) {
    constexpr std::string_view kExtras[] = {"AE_STORY", "CREDITS", "JAN2K3N", "L2_MUS_N", "L4_MUS_N", "MAKE_OFN", "MAY2K2N", "SOUNDOFN"};
    std::string name = m.file.substr(0, m.file.rfind('.'));
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::toupper(c)); });
    return std::find(std::begin(kExtras), std::end(kExtras), name) == std::end(kExtras);
}
int Scale(const Movie&) { return 4; }

bool ReadHeader(const std::string& file, const std::string& d, Movie& m) {
    // BIKi, u32 size, frames, largest frame, frames, width, height, rate, its divisor
    if (d.size() < kMovieKeyBytes || !d.starts_with("BIKi")) return false;
    auto at = [&](size_t i) {
        uint32_t v;
        std::memcpy(&v, d.data() + i, 4);
        return v;
    };
    uint32_t w = at(20), h = at(24);
    m = {file, MovieKey(d.data()), int(w), int(h), at(8), at(28), at(32)};
    return w >= 16 && h >= 16 && w <= 1024 && h <= 1024 && w % 2 == 0 && h % 2 == 0 && m.frames && m.frames < 1000000 && m.rate &&
           m.per && m.rate / m.per <= 120;
}

std::string FileName(const Movie& m) {
    std::string stem = m.file.substr(0, m.file.rfind('.'));
    for (char& c : stem)
        if (!std::isalnum(uint8_t(c)) && c != '-') c = '_';
    return KeyText(m.key) + "_" + stem + ".mp4";
}

bool ReadGame(const source::Check& good, std::vector<Movie>& out, Work& work, std::string& error) {
    if (good.verdict != source::Verdict::Good) {
        error = good.message;
        return false;
    }
    std::set<uint64_t> seen;
    auto add = [&](const std::string& name, const std::string& head) {
        Movie m;
        if (ReadHeader(name, head, m) && seen.insert(m.key).second) out.push_back(m);
    };
    if (good.iso) {
        kernel::Disc disc;
        if (!disc.Open(good.path, error)) return false;
        const auto* dir = disc.Find(kFolder);
        for (size_t i = 0; dir && i < dir->children.size() && !work.Cancelled(); i++) {
            std::string head(kMovieKeyBytes, '\0');
            const auto& e = dir->children[i];
            if (!e.dir && Lower(e.name).ends_with(".bik") && e.size >= head.size() &&
                disc.Read(e, 0, head.data(), uint32_t(head.size())) == head.size())
                add(e.name, head);
        }
    } else {
        std::error_code ec;
        for (auto& e : fs::directory_iterator(good.path / kFolder, ec)) {
            std::string name = Utf8(e.path().filename()), head(kMovieKeyBytes, '\0');
            std::ifstream f(e.path(), std::ios::binary);
            if (Lower(name).ends_with(".bik") && f.read(head.data(), std::streamsize(head.size()))) add(name, head);
        }
    }
    if (Stopped(work, error)) return false;
    if (!out.empty()) return true;
    error = "No movies were found in your copy of the game.";
    return false;
}

// ---- MP4 files

Media::Media() {
    com_ = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    ready_ = Functions().ok && SUCCEEDED(Functions().startup(MF_VERSION, MFSTARTUP_LITE));
}

Media::~Media() {
    if (ready_) Functions().shutdown();
    if (com_) CoUninitialize();
}

struct Writer::State {
    ComPtr<IMFSinkWriter> writer;
    DWORD stream = 0;
    int w = 0, h = 0;
    uint32_t rate = 0, per = 0;
    uint64_t frames = 0;
};

Writer::Writer() = default;
Writer::~Writer() = default;

bool Writer::Open(const fs::path& mp4, int w, int h, uint32_t rate, uint32_t per, std::string& error) {
    const Mf& mf = Functions();
    if (!mf.ok) {
        error = "Windows' Media Foundation is missing.";
        return false;
    }
    s_ = std::make_unique<State>();
    *s_ = {nullptr, 0, w, h, rate, per, 0};
    ComPtr<IMFAttributes> options, how;
    if (Failed(mf.attributes(&options, 1), "write a movie", error) || Failed(mf.attributes(&how, 4), "write a movie", error)) return false;
    options->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
    how->SetUINT32(CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_Quality);
    how->SetUINT32(CODECAPI_AVEncCommonQuality, kQuality);
    how->SetUINT32(CODECAPI_AVEncMPVGOPSize, kKeyFrames);
    how->SetUINT32(CODECAPI_AVEncMPVDefaultBPictureCount, 0);
    ComPtr<IMFMediaType> out = VideoType(MFVideoFormat_H264, w, h, rate, per), in = VideoType(MFVideoFormat_NV12, w, h, rate, per);
    if (!out || !in) {
        error = "Windows could not write a movie.";
        return false;
    }
    out->SetUINT32(MF_MT_AVG_BITRATE, uint32_t(double(w) * h * rate / per * kBitsAPixel));
    out->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
    in->SetUINT32(MF_MT_DEFAULT_STRIDE, uint32_t(w));
    return !Failed(mf.writer(mp4.c_str(), nullptr, options.Get(), &s_->writer), "make the movie file", error) &&
           !Failed(s_->writer->AddStream(out.Get(), &s_->stream), "write H.264", error) &&
           !Failed(s_->writer->SetInputMediaType(s_->stream, in.Get(), how.Get()), "write H.264", error) &&
           !Failed(s_->writer->BeginWriting(), "write H.264", error);
}

bool Writer::Add(const Picture& p, std::string& error) {
    const Mf& mf = Functions();
    if (!s_ || p.width != s_->w || p.height != s_->h) {
        error = "A frame has the wrong size.";
        return false;
    }
    DWORD size = DWORD(p.width) * DWORD(p.height) * 3 / 2;
    ComPtr<IMFMediaBuffer> buffer;
    ComPtr<IMFSample> sample;
    BYTE* to = nullptr;
    if (Failed(mf.buffer(size, &buffer), "write a frame", error) || Failed(buffer->Lock(&to, nullptr, nullptr), "write a frame", error)) return false;
    ToNv12(p, to);
    buffer->Unlock();
    buffer->SetCurrentLength(size);
    int64_t at = TimeOf(s_->frames, s_->rate, s_->per), next = TimeOf(++s_->frames, s_->rate, s_->per);
    if (Failed(mf.sample(&sample), "write a frame", error)) return false;
    sample->AddBuffer(buffer.Get());
    sample->SetSampleTime(at);
    sample->SetSampleDuration(next - at);
    return !Failed(s_->writer->WriteSample(s_->stream, sample.Get()), "write a frame", error);
}

bool Writer::Finish(std::string& error) {
    bool ok = s_ && !Failed(s_->writer->Finalize(), "finish the movie file", error);
    s_.reset();
    return ok;
}

bool ReadClip(const fs::path& mp4, Clip& out) {
    out = {};
    ComPtr<IMFMediaType> type;
    ComPtr<IMFSourceReader> reader = OpenClip(mp4, type);
    UINT32 w = 0, h = 0;
    if (!reader || FAILED(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &w, &h))) return false;
    out.width = int(w);
    out.height = int(h);
    return EachSample(reader.Get(), [&](IMFSample*) {
        out.frames++;
        return true;
    });
}

bool Join(const std::vector<fs::path>& parts, const fs::path& mp4, uint32_t rate, uint32_t per, std::string& error) {
    ComPtr<IMFSinkWriter> writer;
    ComPtr<IMFAttributes> options;
    DWORD stream = 0;
    uint64_t frames = 0;
    std::vector<uint8_t> first;  // the encoder's settings, which one file holds once
    for (const fs::path& part : parts) {
        ComPtr<IMFMediaType> type;
        ComPtr<IMFSourceReader> reader = OpenClip(part, type);
        if (!reader) {
            error = Utf8(part.filename()) + " could not be read again.";
            return false;
        }
        UINT32 size = 0;
        type->GetBlobSize(MF_MT_MPEG_SEQUENCE_HEADER, &size);
        std::vector<uint8_t> header(size);
        if (size) type->GetBlob(MF_MT_MPEG_SEQUENCE_HEADER, header.data(), size, nullptr);
        if (!writer) {
            first = header;
            if (Failed(Functions().attributes(&options, 1), "join the movie", error)) return false;
            options->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
            if (Failed(Functions().writer(mp4.c_str(), nullptr, options.Get(), &writer), "make the movie file", error) ||
                Failed(writer->AddStream(type.Get(), &stream), "join the movie", error) ||
                Failed(writer->SetInputMediaType(stream, type.Get(), nullptr), "join the movie", error) ||
                Failed(writer->BeginWriting(), "join the movie", error))
                return false;
        }
        if (header != first || header.empty()) {
            error = "The pieces of a movie do not fit together.";
            return false;
        }
        bool ok = EachSample(reader.Get(), [&](IMFSample* sample) {
            int64_t at = TimeOf(frames, rate, per), next = TimeOf(++frames, rate, per);
            sample->SetSampleTime(at);
            sample->SetSampleDuration(next - at);
            sample->DeleteItem(MFSampleExtension_DecodeTimestamp);  // of the piece; none is needed, the order is the same
            return !Failed(writer->WriteSample(stream, sample), "join the movie", error);
        });
        if (!ok) {
            if (error.empty()) error = Utf8(part.filename()) + " could not be read again.";
            return false;
        }
    }
    return writer && !Failed(writer->Finalize(), "finish the movie file", error);
}

// ---- the programs

hd::Upscaler RealEsrgan(const fs::path& tool, int scale) {
    return [tool, scale](const fs::path& in, const fs::path& out, Work& w, const std::function<void(size_t)>& done, std::string& why) {
        RunResult result;
        std::wstring args = L"-i " + QuoteArg(in.wstring()) + L" -o " + QuoteArg(out.wstring()) + L" -n realesr-animevideov3 -s " +
                            std::to_wstring(scale) + L" -f png";
        bool ran = Run(tool / "realesrgan-ncnn-vulkan.exe", args, tool, result, 3600000, [&] {
            std::error_code e;
            done(size_t(std::distance(fs::directory_iterator(out, e), fs::directory_iterator())));
            return w.Cancelled();
        });
        if (Stopped(w, why)) return false;
        if (ran && result.code == 0) return true;
        why = "Real-ESRGAN did not run. It needs a graphics card with Vulkan and its current driver. " +
              result.output.substr(0, result.output.find('\n'));
        return false;
    };
}

namespace {

Exporter TheGame(const fs::path& exe_dir, int instance) {
    return [=](const Movie& m, uint32_t first, uint32_t count, const fs::path& folder, Work& work, std::string& error) {
        RunResult r;
        std::wstring args = L"--instance " + std::to_wstring(instance) + L" --export-movie " + QuoteArg(Wide(m.file)) + L" " +
                            std::to_wstring(first) + L" " + std::to_wstring(count) + L" " + QuoteArg(folder.wstring());
        bool ran = Run(exe_dir / launch::kGameExe, args, exe_dir, r, 600000, [&] { return work.Cancelled(); });
        if (Stopped(work, error)) return false;
        if (ran && r.code == 0 && r.output.find("done " + std::to_string(count)) != std::string::npos) return true;
        size_t at = r.output.find("error ");
        error = "The game could not decode " + m.file + ". " +
                (at == std::string::npos ? "" : r.output.substr(at + 6, r.output.find('\n', at) - at - 6));
        return false;
    };
}

}  // namespace

// ---- the component

HdMovies::HdMovies(fs::path exe_dir, Set set, Parts parts, hd::HdTextures::Tool tool)
    : exe_dir_(std::move(exe_dir)), set_(set), parts_(std::move(parts)), tool_(std::move(tool)) {
    CleanUp();  // of an install that was cut off with the launcher; only one launcher runs in a folder
}

fs::path HdMovies::Folder() const { return exe_dir_ / "movies" / (set_ == Set::Moves ? "hd_moves" : "hd_films"); }
fs::path HdMovies::WorkFolder() const { return exe_dir_ / "movies" / (set_ == Set::Moves ? "work_moves" : "work_films"); }

std::string HdMovies::Name() const { return set_ == Set::Moves ? "HD move demos" : "HD movies"; }

std::string HdMovies::Description() const {
    std::string how = " They are made on this PC from your own copy of the game: the launcher downloads the free program Real-ESRGAN (" +
                      SizeText(tool_.bytes) + ") from GitHub, runs it on your graphics card and deletes it again. ";
    std::string text = set_ == Set::Moves
        ? "The 45 small movies of the View Moves screen, four times the size of the originals." + how + "It takes some minutes."
        : "The five full-screen movies of the game itself, four times the size of the originals; the game's own sound stays. Those in Extras are left as they are." + how + "It takes one to two hours.";
    std::error_code ec;
    if (fs::exists(WorkFolder() / "version.txt", ec)) text += " It was stopped before: what was finished is kept, and Install goes on from there.";
    else text += " You can stop and go on later.";
    return text;
}

uint64_t HdMovies::DiskBytes() const { return set_ == Set::Moves ? 100ull << 20 : 1450ull << 20; }

bool HdMovies::Installed() {
    std::vector<Entry> files;
    bool there = ReadManifest(Folder(), files);
    older_ = there && set_ == Set::Films && std::any_of(files.begin(), files.end(), [](const Entry& e) { return e.width <= kOldFilms; });
    return there;
}

std::string HdMovies::Update() {
    return older_ ? "An older set is installed, twice the size of the originals. Update makes a new one, four times their size and sharp "
                    "at 4K. The old one stays in use until the new one is done." : "";
}

// asked every frame
std::string HdMovies::Blocker() {
    uint64_t now = GetTickCount64();
    if (checked_ && now - checked_ < 1000) return blocker_;
    checked_ = now;
    wchar_t system[MAX_PATH] = L"";
    GetSystemDirectoryW(system, MAX_PATH);
    std::error_code ec;
    if (!parts_.reader && source::FindAssets(exe_dir_).empty()) blocker_ = "Set up your copy of the game first.";
    else if (launch::Running(exe_dir_)) blocker_ = "Close the game first.";
    else if (!parts_.exporter && !fs::exists(exe_dir_ / "AlterEcho.dll", ec)) blocker_ = "Start the game once first: it decodes the movies, and its first start prepares it.";
    else if (!fs::exists(fs::path(system) / "mfreadwrite.dll", ec)) blocker_ = "This edition of Windows needs the Media Feature Pack, an optional feature in its settings.";
    else if (!parts_.upscaler && !fs::exists(fs::path(system) / "vulkan-1.dll", ec)) blocker_ = "This needs a graphics card with Vulkan and its current driver.";
    else blocker_.clear();
    return blocker_;
}

// removes what is not worth keeping, and the folder with it when nothing else is there
void HdMovies::CleanUp() {
    std::error_code ec;
    fs::path work = WorkFolder();
    if (!fs::exists(work, ec)) return;
    fs::remove_all(work / "batch", ec);
    fs::remove_all(work / "tool", ec);
    auto empty = [&](const char* name) {
        fs::remove(work / name, ec);  // only when it is
        return !fs::exists(work / name, ec);
    };
    std::vector<fs::path> movies;
    for (auto& e : fs::directory_iterator(work / "parts", ec)) movies.push_back(e.path());
    for (const fs::path& m : movies) {
        fs::remove(m / "half.mp4", ec);
        fs::remove(m, ec);
    }
    bool nothing = empty("parts");
    if (empty("new") && nothing) fs::remove_all(work, ec);
    fs::remove(exe_dir_ / "movies", ec);
}

bool HdMovies::GetTool(Work& work, std::string& error) {
    fs::path zip = WorkFolder() / "tool.zip", folder = WorkFolder() / "tool";
    std::error_code ec;
    // kept while the movies are unfinished
    if (!fs::exists(zip, ec) || Sha256File(zip) != tool_.sha256) {
        work.Step("Downloading Real-ESRGAN");
        if (!DownloadVerified({tool_.url, tool_.sha256, tool_.bytes, zip}, work, error)) return false;
    }
    work.Step("Unpacking Real-ESRGAN");
    fs::create_directories(folder, ec);
    wchar_t system[MAX_PATH] = L"";
    GetSystemDirectoryW(system, MAX_PATH);
    RunResult r;
    bool ok = Run(fs::path(system) / "tar.exe", L"-xf ..\\tool.zip", folder, r, 300000, [&] { return work.Cancelled(); }) && r.code == 0;
    if (Stopped(work, error)) return false;
    if (!ok) error = "Real-ESRGAN could not be unpacked. " + r.output;
    return ok;
}

void HdMovies::ShowProgress(const Movie& m, Work& work) {
    std::string text = "Making " + m.file.substr(0, m.file.rfind('.')) + ", movie " + std::to_string(number_) + " of " + std::to_string(count_);
    if (fresh_) {
        uint64_t minutes = (GetTickCount64() - began_) * (total_ - done_) / fresh_ / 60000 + 1;
        text += minutes < 90 ? ", about " + std::to_string(minutes) + " min left" : ", about " + std::to_string((minutes + 30) / 60) + " h left";
    }
    work.Step(text);
    work.Report(done_, total_);
}

bool HdMovies::MakeMovie(const Movie& m, Work& work, std::string& error) {
    std::error_code ec;
    int scale = Scale(m), w = m.width * scale, h = m.height * scale;
    uint32_t frames = FramesOf(m, parts_.max_frames), step = parts_.batch ? parts_.batch : set_ == Set::Films ? kFilmBatch : kBatch;
    fs::path finished = WorkFolder() / "new" / FileName(m), folder = WorkFolder() / "parts" / KeyText(m.key), batch = WorkFolder() / "batch";
    auto whole = [&](const fs::path& file, uint32_t count) {
        Clip c;
        return fs::exists(file, ec) && ReadClip(file, c) && c.frames == count && c.width == w && c.height == h;
    };
    auto drop = [&](const fs::path& file) {
        fs::remove(file, ec);
        return !fs::exists(file, ec);
    };
    if (whole(finished, frames)) {
        done_ += frames;
        return true;
    }
    fs::create_directories(folder, ec);
    hd::Upscaler upscale = parts_.upscaler ? parts_.upscaler(scale) : RealEsrgan(WorkFolder() / "tool", scale);
    std::vector<fs::path> parts;
    for (uint32_t first = 0; first < frames; first += step) {
        uint32_t count = std::min(step, frames - first);
        fs::path part = folder / Numbered(first, ".mp4"), half = folder / "half.mp4", in = batch / "in", out = batch / "out";
        parts.push_back(part);
        if (Stopped(work, error)) return false;
        if (whole(part, count)) {
            done_ += count;
            continue;
        }
        if (FreeSpace(exe_dir_) < kRoom / 2) {
            error = "The drive is full. Make room and install again: it goes on from here.";
            return false;
        }
        ShowProgress(m, work);
        fs::remove_all(batch, ec);
        fs::create_directories(in, ec);
        fs::create_directories(out, ec);
        if (!parts_.exporter(m, first, count, in, work, error)) return false;
        fs::remove_all(in / "hdd", ec);  // the exporting game's, before the upscaler reads the folder
        if (!upscale(in, out, work, [&](size_t n) { work.Report(done_ + std::min<uint64_t>(n, count) * 9 / 10, total_); }, error)) return false;
        Writer writer;
        if (!drop(half) || !drop(part)) {
            error = Utf8(part) + " is in use.";
            return false;
        }
        if (!writer.Open(half, w, h, m.rate, m.per, error)) return false;
        for (uint32_t n = 0; n < count; n++) {
            if (Stopped(work, error)) return false;
            Picture before, after;
            fs::path name = Numbered(first + n, ".png");
            if (!hd::LoadPng(in / name, before) || before.width != m.width || before.height != m.height) {
                error = "The game did not write every frame of " + m.file + ".";
                return false;
            }
            // a graphics driver in trouble returns black or noise
            if (!hd::LoadPng(out / name, after) || after.width != w || after.height != h || Difference(before, after, scale) > 24) {
                error = "Real-ESRGAN returned broken pictures. A newer graphics driver may help.";
                return false;
            }
            if (!writer.Add(after, error)) return false;
            work.Report(done_ + count * 9 / 10 + n / 10, total_);
        }
        if (!writer.Finish(error)) return false;
        if (!whole(half, count)) {
            error = "Windows did not write every frame of " + m.file + ".";
            return false;
        }
        if (!MoveFileExW(half.c_str(), part.c_str(), MOVEFILE_WRITE_THROUGH)) {
            error = Utf8(part) + " could not be written: " + LastErrorText(GetLastError());
            return false;
        }
        done_ += count;
        fresh_ += count;
    }
    fs::path half = folder / "half.mp4";
    if (parts.size() > 1 && (!drop(half) || !Join(parts, half, m.rate, m.per, error) || !whole(half, frames))) {
        if (error.empty()) error = "The pieces of " + m.file + " could not be joined.";
        return false;
    }
    if (!drop(finished) || !MoveFileExW((parts.size() > 1 ? half : parts[0]).c_str(), finished.c_str(), MOVEFILE_WRITE_THROUGH)) {
        error = Utf8(finished) + " could not be written.";
        return false;
    }
    fs::remove_all(folder, ec);
    return true;
}

bool HdMovies::Make(Work& work, std::string& error) {
    std::error_code ec;
    bool there = Installed();
    if (fs::path mine = InTheWay(); !mine.empty()) {
        error = Utf8(mine) + " is in the way: it is not from here. Move or rename it.";
        return false;
    }
    if (there && !older_) {
        error = "These movies are already there.";
        return false;
    }
    work.Step("Reading the game's movies");
    std::vector<Movie> all, movies;
    if (parts_.reader) {
        if (!parts_.reader(all, work, error)) return false;
    } else {
        source::Check good = source::Current(exe_dir_);
        if (!ReadGame(good, all, work, error)) return false;
        if (launch::CodeState(exe_dir_, good.xbe_sha1) != launch::Code::Ready) {
            error = "Start the game once first: it decodes the movies, and its next start prepares it.";
            return false;
        }
    }
    for (const Movie& m : all)
        if (SetOf(m) == set_ && Wanted(m) && (!parts_.want || parts_.want(m))) movies.push_back(m);
    if (movies.empty()) {
        error = "None of these movies were found in your copy of the game.";
        return false;
    }

    std::string version;
    fs::path stamp = WorkFolder() / "version.txt";
    const std::string head = set_ == Set::Films ? kFilmsHead : kMovesHead;
    if (!ReadFile(stamp, version) || version != head) {
        fs::remove_all(WorkFolder(), ec);
        fs::create_directories(WorkFolder(), ec);
        if (!WriteFileAtomic(stamp, head, error)) return false;
    }
    fs::create_directories(WorkFolder() / "new", ec);
    fs::create_directories(WorkFolder() / "parts", ec);

    // the largest one is there twice while its pieces are joined
    uint64_t bytes = 0, largest = 0, have = 0;
    total_ = done_ = fresh_ = 0;
    for (const Movie& m : movies) {
        uint32_t frames = FramesOf(m, parts_.max_frames);
        total_ += frames;
        bytes += BytesOf(m, frames);
        largest = std::max(largest, BytesOf(m, frames));
    }
    for (fs::recursive_directory_iterator it(WorkFolder(), ec), end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".mp4") have += it->file_size(ec);
    uint64_t need = kRoom + largest + (bytes > have ? bytes - have : 0);
    if (uint64_t free = FreeSpace(exe_dir_); free < need) {
        error = "Not enough space: this needs " + SizeText(need) + " while it works and " + SizeText(free) + " is free.";
        return false;
    }
    if (!parts_.upscaler && !GetTool(work, error)) return false;

    count_ = movies.size();
    began_ = GetTickCount64();
    std::string list = std::string(kManifestHead) + "\n";
    for (number_ = 1; number_ <= count_; number_++) {
        const Movie& m = movies[number_ - 1];
        if (!MakeMovie(m, work, error)) return false;
        list += KeyText(m.key) + " " + std::to_string(FramesOf(m, parts_.max_frames)) + " " + std::to_string(m.width * Scale(m)) + " " +
                std::to_string(m.height * Scale(m)) + " " + std::to_string(m.rate) + " " + std::to_string(m.per) + " " +
                std::to_string(fs::file_size(WorkFolder() / "new" / FileName(m), ec)) + " " + FileName(m) + "\n";
    }
    if (Stopped(work, error) || !WriteFileAtomic(WorkFolder() / "new" / kManifest, list, error)) return false;
    // an older set goes first. Cut off here, the finished new one is still in the work folder and Install takes it from there
    if (there && !RemoveFiles(work, error)) return false;
    // all of them at once, so the game never sees half
    if (!MoveFileExW((WorkFolder() / "new").c_str(), Folder().c_str(), 0)) {
        error = "Could not move the movies into place: " + LastErrorText(GetLastError());
        return false;
    }
    fs::remove_all(WorkFolder(), ec);
    return true;
}

bool HdMovies::Install(Work& work, std::string& error) {
    Media media;
    if (!media.Ready()) {
        error = "Windows' Media Foundation did not start.";
        return false;
    }
    Exporter given = parts_.exporter;
    if (!given) parts_.exporter = TheGame(exe_dir_, set_ == Set::Moves ? 8 : 7);
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);  // no sleep while it works
    bool ok = false;
    try {
        ok = Make(work, error);
    } catch (const std::exception& e) {
        error = e.what();
    }
    if (!ok && work.Cancelled()) error = "Stopped.";
    SetThreadExecutionState(ES_CONTINUOUS);
    parts_.exporter = given;
    CleanUp();
    return ok;
}

fs::path HdMovies::InTheWay() const {
    std::error_code ec;
    if (!fs::exists(Folder(), ec)) return {};
    std::vector<Entry> files;
    if (!ReadManifest(Folder(), files)) return Folder();
    for (auto& f : fs::directory_iterator(Folder(), ec)) {
        std::string name = Utf8(f.path().filename());
        bool ours = name == kManifest || std::any_of(files.begin(), files.end(), [&](const Entry& e) {
                        std::error_code no;
                        return e.name == name && fs::file_size(f.path(), no) == e.bytes && !no;
                    });
        if (!ours) return f.path();
    }
    return {};
}

bool HdMovies::Remove(Work& work, std::string& error) {
    if (!RemoveFiles(work, error)) return false;
    std::error_code ec;
    fs::remove(exe_dir_ / "movies", ec);
    return true;
}

bool HdMovies::RemoveFiles(Work& work, std::string& error) {
    std::vector<Entry> files;
    if (!ReadManifest(Folder(), files)) {
        error = "The list of installed movies is missing, so nothing was removed.";
        return false;
    }
    work.Step(set_ == Set::Moves ? "Removing the HD move demos" : "Removing the HD movies");
    std::error_code ec;
    size_t done = 0, stuck = 0;
    for (const Entry& e : files) {
        // one of another size is the player's own now
        fs::path file = Folder() / e.name;
        if (fs::file_size(file, ec) == e.bytes && !ec && !fs::remove(file, ec)) stuck++;
        work.Report(++done, files.size());
    }
    if (stuck) {
        error = std::to_string(stuck) + " files are in use. Close the game and try again.";
        return false;
    }
    if (!fs::remove(Folder() / kManifest, ec)) {
        error = "The list of installed movies could not be removed: " + LastErrorText(uint32_t(ec.value()));
        return false;
    }
    fs::remove(Folder(), ec);  // stays when the player put something in it
    return true;
}

}  // namespace ae::hdmovies
