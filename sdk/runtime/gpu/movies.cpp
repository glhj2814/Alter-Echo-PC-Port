#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "gpu/movies.h"

#include <windows.h>
#include <initguid.h>  // Media Foundation's ids are made here, no library is linked for them
#include <d3d11.h>
#include <d3d11_4.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cinttypes>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>
#include <unordered_map>

#include "app/app.h"
#include "core/log.h"
#include "kernel/kernel.h"

namespace gpu::movies {

namespace {

namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

constexpr const char* kFolders[] = {"hd_moves", "hd_films"};
constexpr const char* kManifest = "Alter Echo HD movies 1";
constexpr uint32_t kAhead = 8;      // frames decoded past the one shown
constexpr uint32_t kLoopHead = 24;  // a looped movie's first frames stay decoded: it jumps back to them
constexpr uint32_t kDecodeOver = 20;  // a frame this far on is decoded up to, a further one sought
constexpr int kEmptyReads = 400;      // samples without a picture in a row, then the file is given up

struct File {
    fs::path path;
    uint32_t frames = 0, w = 0, h = 0;
    uint64_t rate = 0, divisor = 0;
};

// Windows N has no Media Foundation: it is looked up at run time, and without it there are no HD movies
struct MediaFoundation {
    decltype(&MFStartup) startup = nullptr;
    decltype(&MFCreateAttributes) attributes = nullptr;
    decltype(&MFCreateMediaType) media_type = nullptr;
    decltype(&MFCreateDXGIDeviceManager) device_manager = nullptr;
    decltype(&MFCreateSourceReaderFromURL) reader = nullptr;
    bool ok = false;

    MediaFoundation() {
        HMODULE plat = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        HMODULE rw = LoadLibraryExW(L"mfreadwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!plat || !rw) return;
        Get(plat, "MFStartup", startup);
        Get(plat, "MFCreateAttributes", attributes);
        Get(plat, "MFCreateMediaType", media_type);
        Get(plat, "MFCreateDXGIDeviceManager", device_manager);
        Get(rw, "MFCreateSourceReaderFromURL", reader);
        ok = startup && attributes && media_type && reader && SUCCEEDED(startup(MF_VERSION, MFSTARTUP_LITE));
    }
    template <typename F>
    static void Get(HMODULE dll, const char* name, F& out) {
        out = reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(dll, name)));
    }
};

const MediaFoundation& Mf() {
    static const MediaFoundation mf;
    return mf;
}

// the decoder's own device, apart from the renderer's: the same for D3D11, D3D12 and Vulkan, and none of them waits
struct VideoDevice {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IMFDXGIDeviceManager> manager;
};

// null when the GPU decodes no video; kept for the run, made again after it was lost
std::shared_ptr<VideoDevice> Device() {
    static std::mutex lock;
    static std::shared_ptr<VideoDevice> kept;
    static bool none = false;
    std::lock_guard guard(lock);
    if (kept && FAILED(kept->dev->GetDeviceRemovedReason())) kept.reset();
    if (kept || none) return kept;
    auto d = std::make_shared<VideoDevice>();
    ComPtr<ID3D11Multithread> threads;
    UINT token = 0;
    none = !Mf().device_manager ||
           FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                    D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                    D3D11_SDK_VERSION, &d->dev, nullptr, &d->ctx)) ||
           FAILED(d->ctx.As(&threads)) || FAILED(Mf().device_manager(&token, &d->manager)) ||
           FAILED(d->manager->ResetDevice(d->dev.Get(), token));
    if (none) return nullptr;
    threads->SetMultithreadProtected(TRUE);
    return kept = d;
}

// NV12, BT.709, 16 to 235, to full range BGRA. Colour samples sit on the left pixel of each pair and between two rows
void ToBgra(const uint8_t* luma, const uint8_t* chroma, size_t pitch, Picture& out) {
    const uint32_t w = out.w, h = out.h, half = w / 2;
    std::vector<int16_t> u(w + 2), v(w + 2);  // of each pixel, times 8
    for (uint32_t y = 0; y < h; y++) {
        // the nearer colour row counts three times
        uint32_t row = y / 2;
        uint32_t other = y & 1 ? std::min(row + 1, h / 2 - 1) : (row ? row - 1 : 0);
        const uint8_t* a = chroma + row * pitch;
        const uint8_t* b = chroma + other * pitch;
        for (uint32_t x = 0; x < half; x++) {
            u[x * 2] = int16_t((a[x * 2] * 3 + b[x * 2]) * 2 - 1024);
            v[x * 2] = int16_t((a[x * 2 + 1] * 3 + b[x * 2 + 1]) * 2 - 1024);
        }
        u[w] = u[w - 2];
        v[w] = v[w - 2];
        for (uint32_t x = 1; x < w; x += 2) {
            u[x] = int16_t((u[x - 1] + u[x + 1]) >> 1);
            v[x] = int16_t((v[x - 1] + v[x + 1]) >> 1);
        }
        const uint8_t* from = luma + y * pitch;
        uint8_t* to = out.px.data() + size_t(y) * w * 4;
        for (uint32_t x = 0; x < w; x++) {
            // 16.16 fixed point, the colour's 8 taken off its factors
            int32_t l = (int32_t(from[x]) - 16) * 76309 + 32768;
            int32_t cu = u[x], cv = v[x];
            int32_t blue = (l + cu * 17305) >> 16;
            int32_t green = (l - cu * 1747 - cv * 4366) >> 16;
            int32_t red = (l + cv * 14686) >> 16;
            to[x * 4] = uint8_t(std::clamp(blue, 0, 255));
            to[x * 4 + 1] = uint8_t(std::clamp(green, 0, 255));
            to[x * 4 + 2] = uint8_t(std::clamp(red, 0, 255));
            to[x * 4 + 3] = 255;
        }
    }
}

// one MP4, read on the movie's own thread
class Reader {
public:
    bool Open(const File& f, bool hardware) {
        file_ = f;
        device_ = hardware ? Device() : nullptr;
        if (hardware && !device_) return false;
        ComPtr<IMFAttributes> a;
        if (FAILED(Mf().attributes(&a, 3))) return false;
        // a frame out for each one in; Windows' CPU decoder gives its frames wrong times then
        if (device_) a->SetUINT32(MF_LOW_LATENCY, TRUE);
        if (device_) a->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, device_->manager.Get());
        if (FAILED(Mf().reader(f.path.c_str(), a.Get(), &reader_))) return false;
        reader_->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE);
        ComPtr<IMFMediaType> type;
        return SUCCEEDED(reader_->SetStreamSelection(kVideo, TRUE)) && SUCCEEDED(Mf().media_type(&type)) &&
               SUCCEEDED(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video)) &&
               SUCCEEDED(type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12)) &&
               SUCCEEDED(reader_->SetCurrentMediaType(kVideo, nullptr, type.Get())) && ReadType();
    }

    bool Seek(uint32_t frame) {
        PROPVARIANT to{};
        to.vt = VT_I8;
        to.hVal.QuadPart = LONGLONG((frame * file_.divisor * 10000000ull + file_.rate / 2) / file_.rate);
        return SUCCEEDED(reader_->SetCurrentPosition(GUID{}, to));
    }

    enum class Got { Frame, Nothing, End, Error };
    Got Read(uint32_t& frame) {
        sample_.Reset();
        DWORD flags = 0;
        LONGLONG time = 0;
        if (FAILED(reader_->ReadSample(kVideo, 0, nullptr, &flags, &time, &sample_))) return Got::Error;
        if (flags & MF_SOURCE_READERF_ERROR) return Got::Error;
        if ((flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) && !ReadType()) return Got::Error;
        if (!sample_) return flags & MF_SOURCE_READERF_ENDOFSTREAM ? Got::End : Got::Nothing;
        double n = double(time) * double(file_.rate) / (double(file_.divisor) * 1e7);
        frame = uint32_t(std::max(n + 0.5, 0.0));
        return Got::Frame;
    }

    // the frame just read
    bool Convert(Picture& out) {
        ComPtr<IMFMediaBuffer> buffer;
        if (!sample_) return false;
        if (FAILED(sample_->GetBufferByIndex(0, &buffer))) return false;
        ComPtr<IMFDXGIBuffer> dxgi;
        if (device_ && SUCCEEDED(buffer.As(&dxgi))) return ConvertTexture(dxgi.Get(), out);
        BYTE* p = nullptr;
        DWORD length = 0;
        if (FAILED(buffer->Lock(&p, nullptr, &length))) return false;
        bool whole = uint64_t(stride_) * coded_h_ * 3 / 2 <= length;
        if (whole) ToBgra(p, p + size_t(stride_) * coded_h_, stride_, out);
        buffer->Unlock();
        return whole;
    }

private:
    static constexpr DWORD kVideo = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);

    bool ReadType() {
        ComPtr<IMFMediaType> type;
        UINT64 size = 0;
        if (FAILED(reader_->GetCurrentMediaType(kVideo, &type)) || FAILED(type->GetUINT64(MF_MT_FRAME_SIZE, &size)))
            return false;
        coded_h_ = uint32_t(size);
        UINT32 stride = 0;
        stride_ = SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride)) ? stride : uint32_t(size >> 32);
        return size >> 32 >= file_.w && coded_h_ >= file_.h && stride_ >= file_.w && stride_ < 65536;
    }

    bool ConvertTexture(IMFDXGIBuffer* buffer, Picture& out) {
        ComPtr<ID3D11Texture2D> tex;
        UINT slice = 0;
        if (FAILED(buffer->GetResource(IID_PPV_ARGS(&tex))) || FAILED(buffer->GetSubresourceIndex(&slice))) return false;
        D3D11_TEXTURE2D_DESC d, old{};
        tex->GetDesc(&d);
        if (d.Format != DXGI_FORMAT_NV12 || d.Width < out.w || d.Height < out.h) return false;
        if (staging_) staging_->GetDesc(&old);
        if (old.Width != d.Width || old.Height != d.Height) {
            D3D11_TEXTURE2D_DESC s{d.Width, d.Height, 1, 1, d.Format, {1, 0}, D3D11_USAGE_STAGING, 0,
                                   D3D11_CPU_ACCESS_READ, 0};
            staging_.Reset();
            if (FAILED(device_->dev->CreateTexture2D(&s, nullptr, &staging_))) return false;
        }
        device_->ctx->CopySubresourceRegion(staging_.Get(), 0, 0, 0, 0, tex.Get(), slice, nullptr);
        D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(device_->ctx->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
        const uint8_t* p = static_cast<const uint8_t*>(m.pData);
        ToBgra(p, p + size_t(m.RowPitch) * d.Height, m.RowPitch, out);
        device_->ctx->Unmap(staging_.Get(), 0);
        return true;
    }

    File file_;
    std::shared_ptr<VideoDevice> device_;
    ComPtr<IMFSourceReader> reader_;
    ComPtr<IMFSample> sample_;
    ComPtr<ID3D11Texture2D> staging_;
    uint32_t coded_h_ = 0, stride_ = 0;
};

using PicturePtr = std::shared_ptr<Picture>;

// an HD movie being played, by one player or two: the title blends a loop's end with its start from a second one
struct Movie {
    File file;
    uint64_t key = 0;
    uint32_t w = 0, h = 0;    // the title's own size
    uint32_t frames = 0;      // the title's own count
    bool looped = false;
    uint32_t loop_to = 0;

    std::mutex lock;
    std::condition_variable work;
    bool stop = false;
    uint32_t have = 0;                          // frames the file holds, less once its end came sooner
    std::unordered_map<uint32_t, uint32_t> at;  // player: the frame it shows
    std::map<uint32_t, PicturePtr> done;
    std::set<uint32_t> missing;                 // decoded past without seeing it
    std::vector<PicturePtr> spare;
    uint32_t shown = 0, late = 0;

    // the frame ahead of `from` by n, over the loop's end
    uint32_t After(uint32_t from, uint32_t n) const {
        uint32_t f = from + n;
        return looped && f >= frames ? loop_to + (f - frames) : f;
    }
    bool Lacks(uint32_t f) const { return f < have && !done.count(f) && !missing.count(f); }
    // the most urgent frame not decoded yet
    bool Next(uint32_t& out) const {
        for (uint32_t n = 0; n <= kAhead; n++)
            for (const auto& [player, from] : at)
                if (Lacks(out = After(from, n))) return true;
        for (out = 0; looped && out < kLoopHead; out++)
            if (Lacks(out)) return true;
        return false;
    }
    bool Wanted(uint32_t f) const {
        if (looped && f < kLoopHead) return true;
        for (const auto& [player, from] : at)
            for (uint32_t n = 0; n <= kAhead; n++)
                if (After(from, n) == f) return true;
        return false;
    }
    void DropOld() {
        for (auto it = done.begin(); it != done.end();) {
            if (Wanted(it->first)) {
                ++it;
                continue;
            }
            spare.push_back(it->second);
            it = done.erase(it);
        }
    }
    PicturePtr Blank() {
        for (auto it = spare.begin(); it != spare.end(); ++it) {
            if (it->use_count() > 1) continue;  // still at a texture
            PicturePtr p = *it;
            spare.erase(it);
            return p;
        }
        auto p = std::make_shared<Picture>();
        p->w = file.w;
        p->h = file.h;
        p->px.resize(size_t(file.w) * file.h * 4);
        return p;
    }
};
using MoviePtr = std::shared_ptr<Movie>;

// what guest memory holds: a movie's frame, as long as its bytes are the ones the title's player wrote
struct Place {
    std::weak_ptr<Movie> movie;
    uint32_t frame = 0, w = 0, h = 0, bytes = 0;
    uint64_t sig = 0;
    std::shared_ptr<const Picture> picture;
};

std::mutex g_lock;  // the two below; taken before a movie's
std::unordered_map<uint32_t, MoviePtr> g_players;
std::unordered_map<uint32_t, Place> g_places;  // by guest address
std::atomic<bool> g_playing{false};

const std::unordered_map<uint64_t, File>& Files() {
    static const std::unordered_map<uint64_t, File> files = [] {
        std::unordered_map<uint64_t, File> found;
        for (const char* folder : kFolders) {
            fs::path dir = app::ExeDir() / "movies" / folder;
            std::ifstream list(dir / "manifest.txt");
            std::string line;
            if (!list || !std::getline(list, line)) continue;
            while (!line.empty() && line.back() == '\r') line.pop_back();
            if (line != kManifest) {
                LOGE("HD movies: %s\\manifest.txt is not one this version reads", folder);
                continue;
            }
            while (std::getline(list, line)) {
                std::istringstream words(line);
                uint64_t key = 0, bytes = 0;
                std::string name;
                File f;
                words >> std::hex >> key >> std::dec >> f.frames >> f.w >> f.h >> f.rate >> f.divisor >> bytes >> name;
                bool sane = words && f.frames && f.rate && f.divisor && f.w && f.h && f.w <= 4096 && f.h <= 4096 &&
                            !((f.w | f.h) & 1) && name.find_first_of("\\/:") == std::string::npos;
                if (!sane) continue;
                f.path = dir / name;
                std::error_code ec;
                if (fs::file_size(f.path, ec) != bytes || ec) {
                    LOGE("HD movies: %s is missing or not the size its manifest says", name.c_str());
                    continue;
                }
                found[key] = f;
            }
        }
        if (!found.empty()) LOGR("HD movies: %zu files", found.size());
        return found;
    }();
    return files;
}

// a few bytes of every part of the picture
uint64_t Signature(uint32_t data, uint32_t bytes) {
    constexpr uint32_t kSamples = 128;
    const uint8_t* p = static_cast<const uint8_t*>(kernel::HostPtr(data));
    uint64_t h = bytes;
    if (bytes < 8) return h;
    for (uint32_t i = 0; i < kSamples; i++) {
        uint64_t v;
        std::memcpy(&v, p + uint64_t(bytes - 8) * i / (kSamples - 1), 8);
        h = (h ^ v) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 29;
    }
    return h;
}

// g_lock and the movie's are held
void Deliver(const MoviePtr& m, uint32_t frame, const PicturePtr& p) {
    for (auto& [data, place] : g_places)
        if (!place.picture && place.frame == frame && place.movie.lock() == m) place.picture = p;
}

void GiveUp(const MoviePtr& m, const char* why) {
    LOGE("HD movies: %s: %s, the game's own picture stays", m->file.path.filename().string().c_str(), why);
    std::lock_guard guard(m->lock);
    m->have = 0;
}

// the movie's thread: decodes what Next asks for until the last player closes
void Decode(const MoviePtr& m) {
    if (!Mf().ok) return GiveUp(m, "Windows' Media Foundation is not there");
    auto start = std::chrono::steady_clock::now();
    auto reader = std::make_unique<Reader>();
    bool hardware = reader->Open(m->file, true);
    if (!hardware) {
        reader = std::make_unique<Reader>();
        if (!reader->Open(m->file, false)) return GiveUp(m, "it could not be opened");
    }
    uint32_t pos = 0;  // the frame the reader gives next
    uint32_t sought = 0;  // the last jump's aim: it starts at a key frame, maybe far before it
    int empty = 0;
    bool first = true;
    std::unique_lock lock(m->lock);
    for (;;) {
        uint32_t want = 0;
        m->work.wait(lock, [&] { return m->stop || m->Next(want); });
        if (m->stop) return;
        lock.unlock();
        if (want < pos || want > std::max(pos, sought) + kDecodeOver) {
            if (!reader->Seek(want)) return GiveUp(m, "a jump in it failed");
            pos = sought = want;
        }
        uint32_t frame = 0;
        Reader::Got got = reader->Read(frame);
        PicturePtr made;
        bool failed = got == Reader::Got::Error || (got == Reader::Got::Nothing && ++empty > kEmptyReads);
        if (got == Reader::Got::Frame) {
            empty = 0;
            lock.lock();
            bool use = m->Wanted(frame) && m->Lacks(frame);
            if (use) made = m->Blank();
            lock.unlock();
            if (use && !reader->Convert(*made)) failed = true;
        }
        if (failed) {
            // a GPU without this decoder may only say so at the first frame
            if (!hardware || !first) return GiveUp(m, "it could not be decoded");
            hardware = false;
            pos = 0;
            empty = 0;
            reader = std::make_unique<Reader>();
            if (!reader->Open(m->file, false)) return GiveUp(m, "it could not be opened");
            lock.lock();
            continue;
        }
        if (made && first) {
            first = false;
            double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            LOGR("HD movies: %s, first frame after %.0f ms, decoded by the %s", m->file.path.filename().string().c_str(),
                 ms, hardware ? "GPU" : "CPU");
        }
        std::scoped_lock places(g_lock);
        lock.lock();
        if (got == Reader::Got::End) {
            // the file is shorter than its manifest says, or a seek went past its last frame
            m->have = std::min(m->have, want);
            pos = m->have;
        } else if (got == Reader::Got::Frame) {
            pos = frame + 1;
            if (made) {
                m->done[frame] = made;
                Deliver(m, frame, made);
            }
            if (frame > want && m->Lacks(want)) m->missing.insert(want);
        }
    }
}

}  // namespace

bool HaveFiles() { return !Files().empty(); }

bool Installed() { return app::Get().hd_movies && HaveFiles(); }

void Opened(uint32_t player, uint64_t key, uint32_t w, uint32_t h, uint32_t frames, bool looped, uint32_t loop_to) {
    Closed(player);
    auto found = Files().find(key);
    if (found == Files().end() || !w || !h || !frames) return;
    const File& f = found->second;
    if (f.w % w || f.h % h || f.w / w != f.h / h) {
        LOGE("HD movies: %s is not a whole multiple of the movie's %ux%u", f.path.filename().string().c_str(), w, h);
        return;
    }
    std::lock_guard guard(g_lock);
    for (const auto& [other, m] : g_players) {
        if (m->key != key) continue;
        std::lock_guard inner(m->lock);
        m->at[player] = 0;
        g_players[player] = MoviePtr(m);
        return;
    }
    auto m = std::make_shared<Movie>();
    m->file = f;
    m->key = key;
    m->w = w;
    m->h = h;
    m->frames = frames;
    m->have = std::min(frames, f.frames);
    m->looped = looped && loop_to < frames;
    m->loop_to = loop_to;
    m->at[player] = 0;
    g_players[player] = m;
    g_playing = true;
    std::thread([m] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        Decode(m);
        CoUninitialize();
    }).detach();
}

void Closed(uint32_t player) {
    if (!g_playing) return;
    std::lock_guard guard(g_lock);
    auto it = g_players.find(player);
    if (it == g_players.end()) return;
    MoviePtr m = it->second;
    g_players.erase(it);
    std::lock_guard inner(m->lock);
    m->at.erase(player);
    if (!m->at.empty()) return;
    m->stop = true;
    m->work.notify_all();
    LOGR("HD movies: %s closed, %u frames shown, %u of them not ready in time", m->file.path.filename().string().c_str(),
         m->shown, m->late);
    // the last picture may still be drawn; places of movies closed before go
    std::erase_if(g_places, [&](const auto& p) { return p.second.movie.lock() != m; });
}

void Copied(uint32_t player, uint32_t frame, uint32_t data, uint32_t bytes) {
    if (!g_playing) return;
    std::lock_guard guard(g_lock);
    auto it = g_players.find(player);
    if (it == g_players.end()) {
        g_places.erase(data);
        return;
    }
    MoviePtr m = it->second;
    Place& p = g_places[data];
    p = {m, frame, m->w, m->h, bytes, Signature(data, bytes), nullptr};
    std::lock_guard inner(m->lock);
    uint32_t& at = m->at[player];
    bool fresh = at != frame || !m->shown;
    at = frame;
    m->DropOld();
    auto ready = m->done.find(frame);
    if (ready != m->done.end()) p.picture = ready->second;
    if (fresh) {
        m->shown++;
        m->late += !p.picture;
    }
    m->work.notify_all();
}

bool Playing() { return g_playing.load(std::memory_order_relaxed); }

std::shared_ptr<const Picture> Find(uint32_t data, uint32_t w, uint32_t h, bool& wait) {
    wait = false;
    if (!app::Get().hd_movies) return nullptr;
    std::lock_guard guard(g_lock);
    auto it = g_places.find(data);
    if (it == g_places.end()) return nullptr;
    const Place& p = it->second;
    if (p.w != w || p.h != h || Signature(data, p.bytes) != p.sig) return nullptr;
    if (p.picture) return p.picture;
    if (MoviePtr m = p.movie.lock()) {
        std::lock_guard inner(m->lock);
        wait = !m->stop && m->Lacks(p.frame);
    }
    return nullptr;
}

}  // namespace gpu::movies
