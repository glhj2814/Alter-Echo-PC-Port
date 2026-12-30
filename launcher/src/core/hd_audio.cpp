#include "core/hd_audio.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstring>
#include <numbers>
#include <set>
#include <sstream>
#include <thread>

#include "core/launch.h"
#include "kernel/disc.h"

namespace ae::hdaudio {

namespace {

constexpr char kFolder[] = "ODB Data\\ODB MEDIA\\xvg";
constexpr char kManifest[] = "manifest.txt";
constexpr char kManifestHead[] = "Alter Echo HD audio 1";
constexpr uint64_t kRoom = 400ull << 20;  // free space asked for
constexpr size_t kBlockBytes = 36, kBlockSamples = 64;

uint32_t U16(const std::string& d, size_t at) { return uint32_t(uint8_t(d[at]) | uint8_t(d[at + 1]) << 8); }
uint32_t Big32(const std::string& d, size_t at) {
    return uint32_t(uint8_t(d[at])) << 24 | uint32_t(uint8_t(d[at + 1])) << 16 | uint32_t(uint8_t(d[at + 2])) << 8 | uint8_t(d[at + 3]);
}

// dsound::Hash (sdk/runtime/xdk/library_table.h), which names the sounds: the two must stay the same
uint64_t Hash(const std::string& data) {
    uint64_t h = 0xCBF29CE484222325;
    for (char c : data) h = (h ^ uint8_t(c)) * 0x100000001B3;
    return h;
}

std::string KeyText(uint64_t key) {
    char text[17];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(key));
    return text;
}

// the 16 hex digits at the end of a replacement's name, empty without them
std::string KeyInName(const std::string& stem) {
    std::string key = stem.size() < 16 ? "" : Lower(stem.substr(stem.size() - 16));
    return key.find_first_not_of("0123456789abcdef") == std::string::npos ? key : "";
}

const int kIndex[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
const int kStep[89] = {7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,    25,    28,
                       31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,    88,    97,    107,   118,
                       130,   143,   157,   173,   190,   209,   230,   253,   279,   307,   337,   371,   408,   449,   494,
                       544,   598,   658,   724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,
                       2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,
                       9493,  10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};

// ---- the signal processing

// The windowed sinc between the original's samples, for 1/4, 2/4 and 3/4 of the way. Flat to 0.47 of the original
// rate, past 0.53 of it nothing
constexpr int kReach = 48;  // original samples on each side
struct Between {
    double weight[kScale][2 * kReach] = {};
    Between() {
        auto bessel = [](double x) {
            double sum = 1, term = 1;
            for (int k = 1; k < 40; k++) sum += term *= x * x / (4.0 * k * k);
            return sum;
        };
        constexpr double kBeta = 8;
        for (int q = 1; q < kScale; q++) {
            double sum = 0;
            for (int i = 0; i < 2 * kReach; i++) {
                double t = double(i - kReach + 1) - double(q) / kScale, part = t / kReach;
                double sinc = std::sin(std::numbers::pi * t) / (std::numbers::pi * t);
                weight[q][i] = sinc * bessel(kBeta * std::sqrt(std::max(0.0, 1 - part * part))) / bessel(kBeta);
                sum += weight[q][i];
            }
            for (double& w : weight[q]) w /= sum;
        }
    }
};

// What comes before the sound and after it. The files do not tell which ones the game repeats, but one that stops at
// a level that is heard is likely one of them: its ends then belong together.
class Around {
public:
    explicit Around(const Samples& x) : x_(x) {
        size_t last = std::min<size_t>(x.size(), 64);
        double peak = 0, end = 0;
        for (float v : x) peak = std::max(peak, double(std::fabs(v)));
        for (size_t i = x.size() - last; i < x.size(); i++) end += double(x[i]) * x[i];
        repeats_ = last && std::sqrt(end / double(last)) > 0.01 * peak;
    }
    bool Repeats() const { return repeats_; }
    double At(int64_t i) const {
        int64_t n = int64_t(x_.size());
        if (i >= 0 && i < n) return x_[size_t(i)];
        return repeats_ ? x_[size_t((i % n + n) % n)] : 0;
    }

private:
    const Samples& x_;
    bool repeats_ = false;
};

// from: the first original sample, may be before the sound
std::vector<double> ResamplePart(const Around& x, int64_t from, size_t count) {
    static const Between between;
    std::vector<double> in(count + 2 * kReach), out(count * kScale);
    for (size_t i = 0; i < in.size(); i++) in[i] = x.At(from + int64_t(i) - kReach + 1);
    for (size_t i = 0; i < count; i++) {
        out[i * kScale] = in[i + kReach - 1];
        for (int q = 1; q < kScale; q++) {
            double sum = 0;
            for (int k = 0; k < 2 * kReach; k++) sum += in[i + size_t(k)] * between.weight[q][k];
            out[i * kScale + size_t(q)] = sum;
        }
    }
    return out;
}

using Complex = std::complex<double>;
constexpr int kFft = 512;         // new samples a frame: 11.6 ms at 44.1 kHz
constexpr int kHop = kFft / 4;
constexpr int kTop = kFft / 8;    // the bin where the original ends, half its rate
constexpr int kLow = kTop / 2;    // most of the octave below it is what the new band is made from,
constexpr int kMid = kLow + 14;   // in two halves
constexpr int kEnd = kLow + 28;

void Fft(std::vector<Complex>& a, bool back) {
    static const std::vector<Complex> turn = [] {
        std::vector<Complex> t(kFft / 2);
        for (int i = 0; i < kFft / 2; i++) t[size_t(i)] = std::polar(1.0, -2 * std::numbers::pi * i / kFft);
        return t;
    }();
    for (size_t i = 1, j = 0; i < kFft; i++) {
        size_t bit = kFft / 2;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= kFft; len *= 2) {
        for (size_t i = 0; i < kFft; i += len) {
            for (size_t k = 0; k < len / 2; k++) {
                Complex w = turn[k * (kFft / len)];
                Complex u = a[i + k], v = a[i + k + len / 2] * (back ? std::conj(w) : w);
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
            }
        }
    }
}

double Db(double power) { return 10 * std::log10(power + 1e-20); }
double FromDb(double db) { return std::pow(10.0, db / 20); }

// How loud the new band is, in dB against 1/4 to 0.4 of the original rate. In 100 of the game's own 48 kHz recordings
// the bands above are at -7.5 (0.5 to 0.73 of an 11 kHz rate), -12 (to 1.0) and -18 (to 1.45), whatever the slope
// below. This stays under that: against 28 others of them it came out 6 to 9 dB low in the middle.
double Envelope(double hz, double rate) {
    constexpr double kFadeFrom = 12000, kFadeTo = 16000;  // room for sounds the game plays faster
    if (hz >= kFadeTo) return -200;
    double db = -10 - 12 * std::log2(hz / (0.6 * rate));
    if (hz > kFadeFrom) db -= 30 * (hz - kFadeFrom) / (kFadeTo - kFadeFrom);
    return db;
}

struct Frame {
    std::vector<Complex> bins;  // to half the new rate
    double low = 0, high = 0, octave = 0;  // mean power of the octave and its halves,
    double level = 0, whole = 0;           // of 1/4 to 0.4 of the rate, and of everything
    double flat = 0;  // of the octave: 1 for one level in all bins, about 0.5 for noise, near 0 for tones
};

Frame Analyse(const std::vector<double>& x, size_t at, const std::vector<double>& window) {
    std::vector<Complex> a(kFft);
    for (size_t i = 0; i < kFft; i++) a[i] = x[at + i] * window[i];
    Fft(a, false);
    Frame f;
    f.bins.assign(a.begin(), a.begin() + kFft / 2);
    auto mean = [&](int from, int to) {
        double sum = 0;
        for (int k = from; k < to; k++) sum += std::norm(a[size_t(k)]);
        return sum / (to - from);
    };
    f.low = mean(kLow, kMid);
    f.high = mean(kMid, kEnd);
    f.octave = mean(kLow, kEnd);
    f.level = mean(kLow, kLow + 20);
    f.whole = mean(1, kEnd);
    double logs = 0;
    for (int k = kLow; k < kEnd; k++) logs += std::log(std::norm(a[size_t(k)]) + 1e-20);
    f.flat = std::exp(logs / (kEnd - kLow)) / (f.octave + 1e-20);
    return f;
}

std::vector<Frame> AnalyseAll(const std::vector<double>& x, const std::vector<double>& window) {
    std::vector<Frame> frames;
    for (size_t at = 0; at + kFft <= x.size(); at += kHop) frames.push_back(Analyse(x, at, window));
    return frames;
}

// puts frame m, given up to half the new rate, where it belongs
void AddFrame(std::vector<Complex>& a, size_t m, const std::vector<double>& window, std::vector<double>& out) {
    for (int k = 1; k < kFft / 2; k++) a[size_t(kFft - k)] = std::conj(a[size_t(k)]);
    Fft(a, true);
    for (size_t i = 0; i < kFft; i++) out[m * kHop + i] += a[i].real() * window[i] / (1.5 * kFft);
}

// The octave below the end of the original, copied up again and again and shaped to Envelope. Part of it is noise that
// rises and falls with that octave, more of it from the second copy on, as copies alone would ring at their distance.
std::vector<double> HighBand(const std::vector<double>& x, uint32_t rate) {
    constexpr int kOctave = kEnd - kLow;
    static_assert(kOctave % 4 == 0 && kTop % 4 == 0);  // so a copy's phase goes on from frame to frame
    std::vector<double> window(kFft), noise(x.size()), out(x.size());
    for (int i = 0; i < kFft; i++) window[size_t(i)] = 0.5 - 0.5 * std::cos(2 * std::numbers::pi * i / kFft);
    std::vector<Frame> frames = AnalyseAll(x, window);
    for (size_t m = 0; m < frames.size(); m++) {
        std::vector<Complex> a(kFft);
        std::copy(frames[m].bins.begin() + kLow, frames[m].bins.begin() + kEnd, a.begin() + kLow);
        AddFrame(a, m, window, noise);
    }
    uint32_t dice = 1;
    for (double& v : noise) {
        dice = dice * 1664525 + 1013904223;
        if (dice >> 31) v = -v;
    }
    std::vector<Frame> noise_frames = AnalyseAll(noise, window);
    constexpr double kSpread = double(kFft) / (2 * kOctave);  // the octave's power is over all bins now
    std::vector<double> envelope(kFft / 2);
    double bin_hz = double(rate) * kScale / kFft;
    for (int k = kTop - 2; k < kFft / 2; k++) envelope[size_t(k)] = Envelope(k * bin_hz, rate);
    for (size_t m = 0; m < frames.size(); m++) {
        const Frame& f = frames[m];
        double low = 0, high = 0, flat = 0;
        size_t first = m < 2 ? 0 : m - 2, last = std::min(m + 3, frames.size());
        for (size_t i = first; i < last; i++) low += frames[i].low, high += frames[i].high, flat += frames[i].flat;
        flat /= double(last - first);
        double tilt = std::clamp(Db(high) - Db(low), -12.0, 12.0);  // over the 14 bins between the halves
        double held = std::clamp(Db(flat / 0.3), -9.0, 0.0);        // tones copied up would be out of tune
        held += std::min(0.0, Db(f.level) - Db(f.whole) + 30);      // what is left there is the codec's noise
        double to_copy = std::clamp(Db(f.level) - Db(f.low), -6.0, 6.0);
        double to_noise = std::clamp(Db(f.level) - Db(f.octave), -6.0, 6.0) + Db(kSpread);
        std::vector<Complex> a(kFft);
        for (int k = kTop - 2; k < kFft / 2 && envelope[size_t(k)] > -200; k++) {
            int above = k - (kLow + kOctave);  // 2 and up
            int from = kLow + above % kOctave;
            double wanted = envelope[size_t(k)] + held + (k == kTop - 2 ? -6 : k == kTop - 1 ? -2 : 0);
            double slope = tilt * (from - (kLow + kMid - 1) / 2.0) / (kMid - kLow);  // the copy's own
            double share = above < kOctave ? 0.25 : 0.5;
            a[size_t(k)] = f.bins[size_t(from)] * FromDb(wanted + to_copy - slope) * std::sqrt(1 - share) +
                           noise_frames[m].bins[size_t(k)] * FromDb(wanted + to_noise) * std::sqrt(share);
        }
        AddFrame(a, m, window, out);
    }
    return out;
}

// ---- files

template <typename F>
void Parallel(size_t count, F&& each) {
    std::atomic<size_t> next{0};
    auto run = [&] {
        for (size_t i; (i = next++) < count;) each(i);
    };
    std::vector<std::thread> threads;
    size_t n = std::clamp<size_t>(std::thread::hardware_concurrency() / 2, 1, 8);
    for (size_t i = 1; i < n; i++) threads.emplace_back(run);
    run();
    for (std::thread& t : threads) t.join();
}

bool Stopped(const Work& work, std::string& error) {
    if (work.Cancelled()) error = "Stopped.";
    return work.Cancelled();
}

struct Entry {
    std::string hash, name;
};

bool ReadManifest(const fs::path& folder, std::vector<Entry>& files) {
    std::string text, line;
    if (!ReadFile(folder / kManifest, text)) return false;
    std::istringstream lines(text);
    if (!std::getline(lines, line) || line != kManifestHead) return false;
    while (std::getline(lines, line)) {
        if (line.size() < 18) continue;
        Entry e{line.substr(0, 16), line.substr(17)};
        // only names this launcher gives: the file must not lead anywhere else
        if (e.name.ends_with(".wav") && !KeyInName(e.name.substr(0, e.name.size() - 4)).empty() && e.name.find_first_of("\\/:") == std::string::npos)
            files.push_back(e);
    }
    return true;
}

}  // namespace

// ---- reading

bool ReadXvag(const std::string& name, const std::string& file, Sound& out) {
    if (file.size() < 80 || file.compare(0, 4, "XVAG") != 0) return false;
    size_t bytes = Big32(file, 12) / kBlockBytes * kBlockBytes;
    uint32_t rate = Big32(file, 16);
    if (!bytes || bytes > file.size() - 80 || rate < 4000 || rate > 48000) return false;
    out = {name, rate, file.substr(80, bytes)};
    // the game rounds the size up to 64 bytes and plays the whole blocks of that: often one more, all zero, thus silent
    out.data.resize((bytes + 63) / 64 * 64 / kBlockBytes * kBlockBytes, '\0');
    return true;
}

uint64_t Key(const Sound& s) { return Hash(s.data); }

std::string FileName(const Sound& s) { return s.name + "_" + KeyText(Key(s)) + ".wav"; }

// as DecodeBlock in sdk/runtime/xdk/dsound.cpp: the first sample is in the block's head, the last is not played
Samples Decode(const Sound& s) {
    Samples out;
    out.reserve(s.data.size() / kBlockBytes * kBlockSamples);
    for (size_t at = 0; at + kBlockBytes <= s.data.size(); at += kBlockBytes) {
        int value = int16_t(U16(s.data, at)), index = std::min<int>(uint8_t(s.data[at + 2]), 88);
        out.push_back(float(value) / 32768);
        for (size_t i = 0; i + 1 < kBlockSamples; i++) {
            int n = uint8_t(s.data[at + 4 + i / 2]) >> (i & 1) * 4 & 15, step = kStep[index], by = step >> 3;
            if (n & 1) by += step >> 2;
            if (n & 2) by += step >> 1;
            if (n & 4) by += step;
            value = std::clamp(n & 8 ? value - by : value + by, -32768, 32767);
            index = std::clamp(index + kIndex[n & 7], 0, 88);
            out.push_back(float(value) / 32768);
        }
    }
    return out;
}

bool Worth(const Sound& s) { return s.rate <= 24000; }

Samples Resample(const Samples& x) {
    std::vector<double> y = ResamplePart(Around(x), 0, x.size());
    return Samples(y.begin(), y.end());
}

Samples Enlarge(const Samples& x, uint32_t rate) {
    if (x.empty()) return {};
    constexpr size_t kPad = 256;  // original samples before and after, for whole frames at both ends
    Around around(x);
    std::vector<double> low = ResamplePart(around, -int64_t(kPad), x.size() + 2 * kPad);
    std::vector<double> high = HighBand(low, rate);
    size_t start = kPad * kScale, count = x.size() * kScale;
    if (around.Repeats()) {  // its end leads into its start: there it fades to what the start has before it
        size_t fade = std::min<size_t>(kFft, count / 4);
        for (size_t i = 0; i < fade; i++) {
            double part = (double(i) + 1) / double(fade + 1) * std::numbers::pi / 2;
            double& h = high[start + count - fade + i];
            h = h * std::cos(part) + high[start - fade + i] * std::sin(part);
        }
    }
    Samples out(count);
    for (size_t i = 0; i < count; i++) out[i] = float(low[start + i] + high[start + i]);
    return out;
}

std::string Wav(const Samples& x, uint32_t rate) {
    bool past = std::any_of(x.begin(), x.end(), [](float v) { return std::lrint(v * 32768) > 32767 || v < -1; });
    uint32_t size = past ? 4 : 2, bytes = uint32_t(x.size()) * size;
    std::string out;
    auto add = [&](uint32_t v, int n) {
        for (int i = 0; i < n; i++) out += char(v >> i * 8);
    };
    out += "RIFF";
    add(36 + bytes, 4);
    out += "WAVEfmt ";
    add(16, 4);
    add(past ? 3 : 1, 2);  // float or whole numbers
    add(1, 2);
    add(rate, 4);
    add(rate * size, 4);
    add(size, 2);
    add(size * 8, 2);
    out += "data";
    add(bytes, 4);
    size_t at = out.size();
    out.resize(at + bytes);
    for (float v : x) {
        int16_t whole = int16_t(past ? 0 : std::lrint(v * 32768));
        std::memcpy(&out[at], past ? static_cast<const void*>(&v) : &whole, size);
        at += size;
    }
    return out;
}

bool ReadGame(const source::Check& good, Sounds& out, Work& work, std::string& error) {
    if (good.verdict != source::Verdict::Good) {
        error = good.message;
        return false;
    }
    std::vector<std::string> files;
    kernel::Disc disc;
    if (good.iso) {
        if (!disc.Open(good.path, error)) return false;
        const auto* dir = disc.Find(kFolder);
        for (size_t i = 0; dir && i < dir->children.size(); i++)
            if (!dir->children[i].dir) files.push_back(dir->children[i].name);
    } else {
        std::error_code ec;
        for (auto& e : fs::directory_iterator(good.path / kFolder, ec)) files.push_back(Utf8(e.path().filename()));
    }
    std::erase_if(files, [](const std::string& name) { return !Lower(name).ends_with(".xvg"); });
    std::sort(files.begin(), files.end());
    std::set<uint64_t> had;
    size_t done = 0;
    for (const std::string& name : files) {
        if (Stopped(work, error)) return false;
        std::string data;
        std::vector<uint8_t> bytes;
        bool ok = good.iso ? disc.Load(std::string(kFolder) + "\\" + name, bytes) : ReadFile(good.path / kFolder / Wide(name), data);
        if (!ok) {
            error = name + " could not be read from your copy of the game.";
            return false;
        }
        if (good.iso) data.assign(bytes.begin(), bytes.end());
        Sound s;
        if (ReadXvag(name.substr(0, name.size() - 4), data, s) && had.insert(Key(s)).second) out.push_back(std::move(s));
        work.Report(++done, files.size());
    }
    if (!out.empty()) return true;
    error = "No sounds were found in your copy of the game.";
    return false;
}

// ---- the component

HdAudio::HdAudio(fs::path exe_dir, Reader reader) : exe_dir_(std::move(exe_dir)), reader_(std::move(reader)) {
    // of an install that was cut off with the launcher; only one launcher runs in a folder
    std::error_code ec;
    if (fs::exists(WorkFolder(), ec)) fs::remove_all(WorkFolder(), ec);
}

// the last name in the folder: the game takes the first file for a sound, so the player's own come first
fs::path HdAudio::Folder() const { return exe_dir_ / "sounds" / "replacement" / "~hd"; }
fs::path HdAudio::WorkFolder() const { return exe_dir_ / "sounds" / "hd_work"; }

std::string HdAudio::Description() const {
    return "Clearer sound effects. The game keeps most of them at 11 kHz, which leaves out all high tones. This makes copies at four "
           "times the rate on this PC, from your own copy of the game, and fills in the high tones from the ones that are there. "
           "Music and story speech already have them and stay as they are.";
}

bool HdAudio::Installed() {
    std::vector<Entry> files;
    return ReadManifest(Folder(), files);
}

// asked every frame
std::string HdAudio::Blocker() {
    uint64_t now = GetTickCount64();
    if (checked_ && now - checked_ < 1000) return blocker_;
    checked_ = now;
    if (!reader_ && source::FindAssets(exe_dir_).empty()) blocker_ = "Set up your copy of the game first.";
    else if (launch::Running(exe_dir_)) blocker_ = "Close the game first.";
    else blocker_.clear();
    return blocker_;
}

bool HdAudio::Make(Work& work, std::string& error) {
    std::error_code ec;
    fs::path made = WorkFolder() / "new", pack = exe_dir_ / "sounds" / "replacement";
    if (fs::exists(Folder(), ec)) {
        error = Utf8(Folder()) + " is in the way: it has files that are not from here. Move or rename it.";
        return false;
    }
    if (uint64_t free = FreeSpace(exe_dir_); free < kRoom) {
        error = "Not enough space: this needs " + SizeText(kRoom) + " and " + SizeText(free) + " is free.";
        return false;
    }
    fs::create_directories(made, ec);
    if (ec) {
        error = "Could not make the folder " + Utf8(made) + ": " + LastErrorText(uint32_t(ec.value()));
        return false;
    }
    work.Step("Reading the game's sounds");
    Sounds sounds;
    if (!(reader_ ? reader_(sounds, work, error) : ReadGame(source::Current(exe_dir_), sounds, work, error))) return false;

    // what the player already replaced is left out
    std::set<std::string> own;
    for (fs::recursive_directory_iterator it(pack, ec), end; !ec && it != end; it.increment(ec))
        if (Lower(Utf8(it->path().extension())) == ".wav") own.insert(KeyInName(Utf8(it->path().stem())));
    std::erase_if(sounds, [&](const Sound& s) { return !Worth(s) || own.count(KeyText(Key(s))); });

    work.Step("Making the HD sounds");
    std::vector<Entry> files(sounds.size());
    std::atomic<size_t> done{0};
    std::atomic<bool> disk{true};
    Parallel(sounds.size(), [&](size_t i) {
        if (work.Cancelled() || !disk) return;
        const Sound& s = sounds[i];
        std::string wav = Wav(Enlarge(Decode(s), s.rate), s.rate * kScale), why;
        files[i] = {KeyText(Hash(wav)), FileName(s)};
        if (!WriteFileAtomic(made / Wide(files[i].name), wav, why)) disk = false;
        work.Report(++done, sounds.size());
    });
    if (Stopped(work, error)) return false;
    if (!disk) {
        error = "The sounds could not be written. Is the drive full?";
        return false;
    }
    std::string text = std::string(kManifestHead) + "\n";
    for (const Entry& e : files) text += e.hash + " " + e.name + "\n";
    if (!WriteFileAtomic(made / kManifest, text, error)) return false;
    fs::create_directories(pack, ec);
    if (Stopped(work, error)) return false;
    // all of them at once, so the game never sees half
    if (MoveFileExW(made.c_str(), Folder().c_str(), 0)) return true;
    error = "Could not move the sounds into place: " + LastErrorText(GetLastError());
    return false;
}

bool HdAudio::Install(Work& work, std::string& error) {
    bool ok = false;
    try {
        ok = Make(work, error);
    } catch (const std::exception& e) {
        error = e.what();
    }
    std::error_code ec;
    fs::remove_all(WorkFolder(), ec);
    fs::remove(exe_dir_ / "sounds" / "replacement", ec);  // both only when they are empty
    fs::remove(exe_dir_ / "sounds", ec);
    return ok;
}

bool HdAudio::Remove(Work& work, std::string& error) {
    std::vector<Entry> files;
    if (!ReadManifest(Folder(), files)) {
        error = "The list of installed sounds is missing, so nothing was removed.";
        return false;
    }
    work.Step("Removing the HD sounds");
    std::error_code ec;
    size_t done = 0, stuck = 0;
    for (const Entry& e : files) {
        // one that was changed since is the player's own now
        std::string data;
        fs::path file = Folder() / Wide(e.name);
        if (ReadFile(file, data) && KeyText(Hash(data)) == e.hash && !fs::remove(file, ec)) stuck++;
        work.Report(++done, files.size());
    }
    if (stuck) {
        error = std::to_string(stuck) + " files are in use. Close the game and try again.";
        return false;
    }
    if (!fs::remove(Folder() / kManifest, ec)) {
        error = "The list of installed sounds could not be removed: " + LastErrorText(uint32_t(ec.value()));
        return false;
    }
    fs::remove(Folder(), ec);  // stays when the player put something in it
    fs::remove(exe_dir_ / "sounds" / "replacement", ec);
    fs::remove(exe_dir_ / "sounds", ec);
    return true;
}

}  // namespace ae::hdaudio
