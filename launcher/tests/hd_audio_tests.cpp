// The HD audio. Without a command: made-up sounds, in a work folder. By hand, with a real copy of the game:
//   hd_audio_tests <work folder>
//   hd_audio_tests real <exe dir> <out.csv>          length, level, bands and change below 5 kHz of every sound
//   hd_audio_tests heldout <exe dir>                 48 kHz recordings cut to 12 kHz, enlarged and compared
//   hd_audio_tests pairs <exe dir> <folder> <name>.. before and after as WAV files
//   hd_audio_tests install|remove <exe dir>
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <numbers>

#include "check.h"
#include "core/hd_audio.h"

using namespace ae;
using namespace ae::hdaudio;

namespace {

constexpr double kPi = std::numbers::pi;

double Db(double power) { return 10 * std::log10(power + 1e-20); }

double Power(const Samples& x, size_t from = 0, size_t to = SIZE_MAX) {
    double sum = 0;
    to = std::min(to, x.size());
    for (size_t i = from; i < to; i++) sum += double(x[i]) * x[i];
    return to > from ? sum / double(to - from) : 0;
}

double Peak(const Samples& x) {
    double peak = 0;
    for (float v : x) peak = std::max(peak, double(std::fabs(v)));
    return peak;
}

// A low pass of its own, not the module's: for 11 kHz flat to 4.8 kHz and 80 dB down past 5.1.
// step 4 takes every fourth sample of the enlarged sound, step 1 the original's by the same curve
constexpr int kTaps = 1201, kHalf = kTaps / 2;
const std::vector<double>& LowPass() {
    static const std::vector<double> taps = [] {
        std::vector<double> h(kTaps);
        double sum = 0, cut = 4.95 / 44.1;
        for (int i = 0; i < kTaps; i++) {
            double t = i - kHalf, w = 2 * kPi * i / (kTaps - 1);
            double window = 0.35875 - 0.48829 * std::cos(w) + 0.14128 * std::cos(2 * w) - 0.01168 * std::cos(3 * w);
            h[size_t(i)] = window * (t == 0 ? 2 * cut : std::sin(2 * kPi * cut * t) / (kPi * t));
            sum += h[size_t(i)];
        }
        for (double& v : h) v /= sum;
        return h;
    }();
    return taps;
}
Samples Low(const Samples& x, int step) {
    const std::vector<double>& h = LowPass();
    int64_t n = int64_t(x.size()) / step;
    Samples out(static_cast<size_t>(n));
    int skip = kScale / step;  // the taps that meet samples
    int64_t reach = kHalf / skip;
    for (int64_t i = 0; i < n; i++) {
        double sum = 0;
        for (int64_t k = -reach; k <= reach; k++) {
            int64_t at = i * step + k;
            if (at >= 0 && at < int64_t(x.size())) sum += x[size_t(at)] * h[size_t(kHalf + k * skip)];
        }
        out[size_t(i)] = float(sum * skip);
    }
    return out;
}

// the power from low to high Hz, by a plain transform of overlapping pieces
std::map<int, double> Bands(const Samples& x, uint32_t rate, const std::vector<int>& edges) {
    constexpr size_t kSize = 512;
    std::map<int, double> out;
    static std::vector<double> c(kSize), s(kSize), w(kSize);
    for (size_t i = 0; i < kSize; i++) c[i] = std::cos(2 * kPi * double(i) / kSize), s[i] = std::sin(2 * kPi * double(i) / kSize), w[i] = 0.5 - 0.5 * c[i];
    size_t pieces = 0;
    for (size_t at = 0; at + kSize <= x.size(); at += kSize / 2, pieces++)
        for (size_t b = 0; b + 1 < edges.size(); b++)
            for (size_t k = size_t(edges[b]) * kSize / rate + 1; k <= size_t(edges[b + 1]) * kSize / rate && k <= kSize / 2; k++) {
                double re = 0, im = 0;
                for (size_t i = 0; i < kSize; i++) re += x[at + i] * w[i] * c[k * i % kSize], im += x[at + i] * w[i] * s[k * i % kSize];
                out[edges[b]] += (re * re + im * im) * 2 / (kSize * kSize * 0.375);
            }
    for (auto& [edge, power] : out) power /= double(std::max<size_t>(pieces, 1));
    return out;
}

// the error below 5 kHz against the original, in dB of the original there; the ends apart, where both are cut off
double ChangeBelow(const Samples& before, const Samples& after) {
    size_t skip = std::min<size_t>(kHalf / kScale, before.size() / 4);
    Samples a = Low(before, 1), b = Low(after, kScale), d = a;
    for (size_t i = 0; i < a.size(); i++) d[i] = b[i] - a[i];
    return Db(Power(d, skip, d.size() - skip)) - Db(Power(a, skip, a.size() - skip));
}

Samples Noise(size_t n, double level) {
    Samples x(n);
    uint32_t dice = 7;
    for (float& v : x) dice = dice * 1664525 + 1013904223, v = float((dice / 4294967296.0 * 2 - 1) * level);
    return x;
}

// valid blocks of the game's codec that start at the samples and then go anywhere
std::string Encode(const Samples& x) {
    std::string out;
    for (size_t at = 0; at + 64 <= x.size(); at += 64) {
        int16_t first = int16_t(x[at] * 32767);
        out += {char(first), char(first >> 8), char(40), char(0)};
        for (int i = 0; i < 32; i++) out += char((i * 37 + int(at) + first) & 0xFF);
    }
    return out;
}

std::string Xvag(const std::string& data, uint32_t rate) {
    std::string head(80, '\0');
    auto big = [&](size_t at, uint32_t v) {
        for (int i = 0; i < 4; i++) head[at + size_t(i)] = char(v >> (24 - 8 * i));
    };
    head.replace(0, 4, "XVAG");
    big(4, 2);
    big(12, uint32_t(data.size()));
    big(16, rate);
    return head + data;
}

void Files() {
    SECTION("files");
    Sound s;
    std::string block = {char(0x34), char(0x12), 0, 0};  // 0x1234, then one step up of 7 at the smallest step
    block += std::string(32, '\0');
    block[4] = 0x07;
    CHECK(ReadXvag("a", Xvag(block, 11025), s));
    CHECK(s.rate == 11025 && s.data == block && Worth(s));
    Samples x = Decode(s);
    CHECK(x.size() == 64 && x[0] == 0x1234 / 32768.0f);
    CHECK(x[1] == (0x1234 + 11) / 32768.0f);  // 7/8 + 7/4 + 7/2 + 7, each cut to a whole
    CHECK(FileName(s).size() == 1 + 1 + 16 + 4);
    Sound empty{"b", 11025, ""};
    CHECK(Key(empty) == 0xCBF29CE484222325 && FileName(empty) == "b_cbf29ce484222325.wav");
    CHECK(Key({"", 11025, "a"}) == 0xAF63DC4C8601EC8C);  // FNV-1a's published value

    std::string good = Xvag(block + block, 11025);
    CHECK(ReadXvag("a", good, s) && s.data == block + block + std::string(36, '\0'));  // 72 bytes, rounded up to 128
    CHECK(!ReadXvag("a", good.substr(0, good.size() - 1), s));
    CHECK(!ReadXvag("a", good.substr(0, 79), s));
    CHECK(!ReadXvag("a", "", s));
    CHECK(!ReadXvag("a", "RIFF" + good.substr(4), s));
    CHECK(!ReadXvag("a", Xvag("", 11025), s));
    CHECK(!ReadXvag("a", Xvag(block, 0), s));
    CHECK(ReadXvag("a", Xvag(block + "tail", 11025), s) && s.data == block);
    CHECK(ReadXvag("a", Xvag(block, 44100), s) && !Worth(s));

    std::string wav = Wav({0, 0.5f, -1.0f}, 44100);
    CHECK(wav.size() == 44 + 6 && wav[20] == 1 && wav[34] == 16 && wav.substr(44) == std::string("\0\0\0\x40\0\x80", 6));
    wav = Wav({0, 1.5f}, 44100);
    float back = 0;
    std::memcpy(&back, &wav[48], 4);
    CHECK(wav.size() == 44 + 8 && wav[20] == 3 && wav[34] == 32 && back == 1.5f);
}

void Shapes() {
    SECTION("made-up sounds");
    Samples noise = Noise(11025, 0.5), big = Enlarge(noise, 11025), plain = Resample(noise);
    CHECK(big.size() == noise.size() * kScale && plain.size() == big.size());
    double off = 0;
    for (size_t i = 0; i < noise.size(); i++) off = std::max(off, double(std::fabs(plain[i * kScale] - noise[i])));
    CHECK(off == 0);
    double change = ChangeBelow(noise, big);
    std::printf("  noise: change below 5 kHz %.1f dB, level %+.2f dB\n", change, Db(Power(big)) - Db(Power(noise)));
    CHECK(change < -50);
    CHECK(std::fabs(Db(Power(big)) - Db(Power(noise))) < 1);
    auto bands = Bands(big, 44100, {0, 2750, 4500, 5500, 8000, 11000, 16500, 22000});
    for (auto& [edge, power] : bands) std::printf("  from %5d Hz %6.1f dB\n", edge, Db(power));
    CHECK(Db(bands[5500]) < Db(bands[2750]) - 5 && Db(bands[5500]) > Db(bands[2750]) - 14);
    CHECK(bands[8000] < bands[5500] && bands[11000] < bands[5500] && Db(bands[16500]) < Db(bands[2750]) - 45);
    auto none = Bands(plain, 44100, {0, 6200, 22000});
    CHECK(Db(none[6200]) < Db(none[0]) - 60);

    // a tone stays one: next to nothing is made from it
    Samples tone(11025);
    for (size_t i = 0; i < tone.size(); i++) tone[i] = float(0.7 * std::sin(2 * kPi * 1000 * double(i) / 11025));
    Samples big_tone = Enlarge(tone, 11025);
    auto t = Bands(big_tone, 44100, {0, 2000, 22000});
    std::printf("  tone: %.1f dB above 2 kHz\n", Db(t[2000]) - Db(t[0]));
    CHECK(Db(t[2000]) < Db(t[0]) - 55);
    double worst = 0;
    for (size_t i = 2000; i + 2000 < big_tone.size(); i++)
        worst = std::max(worst, std::fabs(big_tone[i] - 0.7 * std::sin(2 * kPi * 1000 * double(i) / 44100)));
    CHECK(worst < 0.002);

    // nothing sounds before it starts, silence stays silent
    Samples click(4096, 0.0f);
    std::copy_n(Noise(1000, 0.9).begin(), 1000, click.begin() + 2000);
    Samples big_click = Enlarge(click, 11025);
    double before = Power(big_click, 0, 8000 - 600), inside = Power(big_click, 8000, 12000), close = Power(big_click, 8000 - 256, 8000 - 64);
    std::printf("  start: %.1f dB up to 14 ms before it, %.1f dB from 6 to 1.5 ms before it\n", Db(before / inside), Db(close / inside));
    CHECK(Db(before / inside) < -80);
    CHECK(Db(close / inside) < -35);
    CHECK(Peak(Enlarge(Samples(640, 0.0f), 11025)) == 0);

    // the seam of a sound that repeats is as smooth as its middle
    Samples loop(11008);
    for (size_t i = 0; i < loop.size(); i++) loop[i] = float(0.3 * std::sin(2 * kPi * 50 * double(i) / double(loop.size())));
    Samples more = Noise(loop.size(), 0.2);
    for (size_t i = 0; i < loop.size(); i++) loop[i] += more[i];
    Samples big_loop = Enlarge(loop, 11025);
    auto bend = [&](size_t i) {  // what a click would raise
        size_t n = big_loop.size();
        return std::fabs(double(big_loop[(i + n - 1) % n]) - 2.0 * big_loop[i % n] + big_loop[(i + 1) % n]);
    };
    double middle = 0, seam = std::max({bend(big_loop.size() - 2), bend(big_loop.size() - 1), bend(0), bend(1)});
    for (size_t i = 1000; i < 40000; i++) middle = std::max(middle, bend(i));
    std::printf("  seam %.3f, middle at most %.3f\n", seam, middle);
    CHECK(seam <= middle);

    for (size_t n : {1u, 2u, 64u, 100u}) {
        Samples small = Enlarge(Noise(n, 0.5), 22050);
        CHECK(small.size() == n * kScale);
        CHECK(std::all_of(small.begin(), small.end(), [](float v) { return std::isfinite(v) && std::fabs(v) < 4; }));
    }
    CHECK(Enlarge({}, 11025).empty());
    // full scale: past it the file keeps the peaks
    Samples loud = Noise(4096, 1.0);
    for (float& v : loud) v = v > 0 ? 0.999f : -1.0f;
    Samples big_loud = Enlarge(loud, 11025);
    std::string wav = Wav(big_loud, 44100);
    CHECK(Peak(big_loud) > 1 && wav[20] == 3 && !std::memcmp(&wav[44], big_loud.data(), big_loud.size() * 4));
    CHECK(Enlarge(noise, 11025) == big);  // the same every time
}

void Installing(const fs::path& work) {
    SECTION("install and remove");
    std::error_code ec;
    fs::path dir = work / ("run" + std::to_string(GetTickCount64()));
    fs::create_directories(dir);
    Sounds sounds;
    for (int i = 0; i < 6; i++) sounds.push_back({"snd" + std::to_string(i), i == 5 ? 44100u : 11025u, Encode(Noise(640 + 64 * size_t(i), 0.5))});
    HdAudio hd(dir, [&](Sounds& out, Work&, std::string&) { return out = sounds, true; });
    Work progress;
    std::string error;
    CHECK(!hd.Installed() && hd.Blocker().empty());
    fs::path own = dir / "sounds" / "replacement" / ("mine_" + FileName(sounds[1]));
    fs::create_directories(own.parent_path());
    CHECK(WriteFileAtomic(own, "mine", error));
    CHECK(hd.Install(progress, error) && hd.Installed());
    CHECK(!fs::exists(hd.WorkFolder()));
    CHECK(std::distance(fs::directory_iterator(hd.Folder()), fs::directory_iterator()) == 5);  // four sounds and the list
    std::string data;
    CHECK(ReadFile(hd.Folder() / FileName(sounds[0]), data) && data == Wav(Enlarge(Decode(sounds[0]), 11025), 44100));
    CHECK(!hd.Install(progress, error) && hd.Installed());  // it is in its own way
    CHECK(WriteFileAtomic(hd.Folder() / FileName(sounds[2]), "changed", error));
    CHECK(hd.Remove(progress, error) && !hd.Installed());
    CHECK(fs::exists(own) && fs::exists(hd.Folder() / FileName(sounds[2])) && !fs::exists(hd.Folder() / FileName(sounds[0])));

    fs::path second = dir / "second";
    fs::create_directories(second);
    HdAudio stopped(second, [&](Sounds& out, Work& w, std::string&) { return w.Cancel(), out = sounds, true; });
    Work cancel;
    CHECK(!stopped.Install(cancel, error) && !stopped.Installed() && !fs::exists(second / "sounds"));
    HdAudio none(second, [](Sounds&, Work&, std::string& why) { return why = "no game", false; });
    Work fresh;
    CHECK(!none.Install(fresh, error) && error == "no game" && !fs::exists(second / "sounds"));
}

bool Game(const fs::path& dir, Sounds& sounds) {
    Work work;
    std::string error;
    if (ReadGame(source::Current(dir), sounds, work, error)) return true;
    std::puts(error.c_str());
    return false;
}

void Spread(const char* what, std::vector<double> v) {
    std::sort(v.begin(), v.end());
    auto at = [&](double part) { return v[size_t(part * double(v.size() - 1))]; };
    std::printf("%-34s least %8.2f  5%% %8.2f  middle %8.2f  95%% %8.2f  most %8.2f\n", what, v[0], at(0.05), at(0.5), at(0.95), v.back());
}

int Real(const fs::path& dir, const fs::path& csv) {
    Sounds sounds;
    if (!Game(dir, sounds)) return 1;
    std::FILE* out = _wfopen(csv.c_str(), L"w");
    if (!out) return 1;
    std::fputs("name,rate,samples,after,level before dB,level change dB,change below 5 kHz dB,peak before,peak after,above end vs whole dB,float\n", out);
    std::vector<double> level, below, peak, added;
    size_t worth = 0, wrong = 0, floats = 0, bytes = 0, largest = 0;
    double enlarge_s = 0;
    for (const Sound& s : sounds) {
        largest = std::max(largest, s.data.size());
        if (!Worth(s)) continue;
        worth++;
        Samples x = Decode(s);
        auto began = std::chrono::steady_clock::now();
        Samples y = Enlarge(x, s.rate);
        enlarge_s += std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
        std::string wav = Wav(y, s.rate * kScale);
        bytes += wav.size();
        bool is_float = wav[20] == 3;
        floats += is_float;
        wrong += y.size() != s.data.size() / 36 * 64 * kScale;
        Samples plain = Resample(x), high = y;
        for (size_t i = 0; i < y.size(); i++) high[i] -= plain[i];
        double quiet = Db(Power(x));
        std::fprintf(out, "%s,%u,%zu,%zu,%.2f,%.3f,%.1f,%.4f,%.4f,%.1f,%d\n", s.name.c_str(), s.rate, x.size(), y.size(), quiet,
                     Db(Power(y)) - quiet, ChangeBelow(x, y), Peak(x), Peak(y), Db(Power(high)) - quiet, is_float);
        if (quiet < -80) continue;  // empty ones have no level to compare
        level.push_back(Db(Power(y)) - quiet);
        below.push_back(ChangeBelow(x, y));
        peak.push_back(Peak(y));
        added.push_back(Db(Power(high)) - quiet);
    }
    std::fclose(out);
    std::printf("%zu different sounds, %zu worth it, %zu of the wrong length, %zu as float, %zu MB, %.1f s on one core\n", sounds.size(),
                worth, wrong, floats, bytes >> 20, enlarge_s);
    Spread("level change dB", level);
    Spread("change below 5 kHz (of 11) dB", below);
    Spread("peak", peak);
    Spread("new band against the whole dB", added);
    // what the game's start of the largest one costs
    std::string data(largest, 'x');
    auto began = std::chrono::steady_clock::now();
    uint64_t keep = 0;
    for (int i = 0; i < 1000; i++) data[0] = char(i), keep += Key({"", 0, data});
    std::printf("hash of the largest, %zu bytes: %.1f us (%d)\n", largest,
                std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - began).count() / 1000, int(keep & 1));
    return wrong != 0;
}

// how far the bands are from the truth, frame by frame, with the new band and without
int HeldOut(const fs::path& dir) {
    std::vector<fs::path> files;
    for (auto& e : fs::directory_iterator(source::FindAssets(dir) / "ODB Data" / "ODB MEDIA" / "xmu"))
        if (!Lower(Utf8(e.path().filename())).starts_with("mus")) files.push_back(e.path());
    std::sort(files.begin(), files.end());
    const std::vector<int> edges = {3000, 4900, 6200, 8000, 11000, 16000};
    std::map<int, std::vector<double>> off;
    size_t used = 0;
    for (size_t f = 3; f < files.size(); f += 40) {  // not the ones the envelope was measured on, those were every 12th from 0
        if (f % 12 == 0) continue;
        std::string d;
        if (!ReadFile(files[f], d) || d.size() < 2048 + 72 * 200) continue;
        Sound left{"", 48000, ""};
        for (size_t at = 2048; at + 72 <= d.size() && at < 2048 + 72 * 1500; at += 72) {
            left.data.append(d, at, 4);
            for (size_t k = 0; k < 8; k++) left.data.append(d, at + 8 + k * 8, 4);
        }
        Samples truth = Decode(left);
        Samples low = Low(truth, kScale);  // to 12 kHz; Low is flat to 5.2 kHz here
        Samples made = Enlarge(low, 12000);
        used++;
        constexpr size_t kPiece = 4096;
        for (size_t at = 0; at + kPiece <= truth.size(); at += kPiece * 4) {
            Samples a(truth.begin() + int64_t(at), truth.begin() + int64_t(at + kPiece)), b(made.begin() + int64_t(at), made.begin() + int64_t(at + kPiece));
            auto real = Bands(a, 48000, edges), ours = Bands(b, 48000, edges);
            if (Db(real[3000]) < -60) continue;
            for (auto& [edge, power] : real) off[edge].push_back(Db(ours[edge]) - Db(power));
        }
    }
    std::printf("%zu recordings. Made band against the real one, dB:\n", used);
    for (auto& [edge, v] : off) Spread(("from " + std::to_string(edge) + " Hz").c_str(), v);
    return 0;
}

int Pairs(const fs::path& dir, const fs::path& to, int count, char** names) {
    Sounds sounds;
    if (!Game(dir, sounds)) return 1;
    fs::create_directories(to);
    for (int i = 0; i < count; i++) {
        auto s = std::find_if(sounds.begin(), sounds.end(), [&](const Sound& v) { return v.name == names[i]; });
        std::string error;
        if (s == sounds.end()) {
            std::printf("%s: not there\n", names[i]);
            continue;
        }
        Samples x = Decode(*s);
        bool ok = WriteFileAtomic(to / (s->name + "_1_before.wav"), Wav(x, s->rate), error) &&
                  WriteFileAtomic(to / (s->name + "_2_after.wav"), Wav(Enlarge(x, s->rate), s->rate * kScale), error);
        std::printf("%s: %.2f s, %s\n", names[i], double(x.size()) / s->rate, ok ? "written" : error.c_str());
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    std::string what = argc > 2 ? argv[1] : "";
    if (what == "real" && argc > 3) return Real(argv[2], argv[3]);
    if (what == "heldout") return HeldOut(argv[2]);
    if (what == "pairs" && argc > 4) return Pairs(argv[2], argv[3], argc - 4, argv + 4);
    if (what == "install" || what == "remove") {
        HdAudio hd(fs::absolute(argv[2]));
        Work work;
        std::string error = hd.Blocker();
        auto began = std::chrono::steady_clock::now();
        bool ok = error.empty() && (what == "install" ? hd.Install(work, error) : hd.Remove(work, error));
        std::printf("%s %s, installed: %d, %.1f s\n", ok ? "done" : "failed:", error.c_str(), hd.Installed(),
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
        return !ok;
    }
    if (argc != 2) return 2;
    Files();
    Shapes();
    Installing(argv[1]);
    return Finish();
}
