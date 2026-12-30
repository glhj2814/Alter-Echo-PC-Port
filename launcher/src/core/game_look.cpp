#include "core/game_look.h"

#include <windows.h>
#include <shlobj.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/hd_audio.h"
#include "core/hd_textures.h"
#include "kernel/disc.h"

namespace ae::look {

namespace {

constexpr char kFont[] = "ODB Data\\ODB MEDIA\\off\\axaxax30pt_italics.off";
constexpr char kMenu[] = "ODB Data\\ODB MEDIA\\clf\\menuSystem.clf";
constexpr char kSliders[] = "ODB Data\\ODB MEDIA\\orf\\preload_data_xbox.orf";
// sounds 0x42 (another row) and 0x43 (confirm) of the game are both this file, the first 12 dB lower
constexpr char kSound[] = "ODB Data\\ODB MEDIA\\xvg\\Menu_Upgrade_Selection.xvg";
constexpr int kPageW = 128, kPageH = 64;  // of a font's texture

template <typename T>
bool Get(const std::string& d, size_t at, T& v) {
    if (at > d.size() || d.size() - at < sizeof(T)) return false;
    std::memcpy(&v, d.data() + at, sizeof(T));
    return true;
}

uint32_t Rgba(int r, int g, int b, int a) { return uint32_t(r) | uint32_t(g) << 8 | uint32_t(b) << 16 | uint32_t(a) << 24; }

// one 4x4 block of DXT1
void Block(const uint8_t* b, uint32_t out[16]) {
    uint16_t c0 = uint16_t(b[0] | b[1] << 8), c1 = uint16_t(b[2] | b[3] << 8);
    auto part = [](uint16_t c, int i) {
        int v = i == 0 ? c >> 11 : i == 1 ? (c >> 5) & 63 : c & 31;
        return i == 1 ? v * 255 / 63 : v * 255 / 31;
    };
    uint32_t colors[4];
    for (int k = 0; k < 4; k++) {
        int v[3];
        for (int i = 0; i < 3; i++) {
            int p = part(c0, i), q = part(c1, i);
            if (k == 0) v[i] = p;
            else if (k == 1) v[i] = q;
            else if (c0 > c1) v[i] = k == 2 ? (2 * p + q) / 3 : (p + 2 * q) / 3;
            else v[i] = k == 2 ? (p + q) / 2 : 0;
        }
        colors[k] = Rgba(v[0], v[1], v[2], c0 <= c1 && k == 3 ? 0 : 255);
    }
    for (int i = 0; i < 16; i++) out[i] = colors[b[4 + i / 4] >> (i % 4 * 2) & 3];
}

// the save icon is a ball on black: past its rim the black becomes clear and the glow stays
void ClearCorners(Picture& p) {
    float cx = p.width * 0.49f, cy = p.height * 0.5f, rim = p.width * 0.39f;
    for (int y = 0; y < p.height; y++)
        for (int x = 0; x < p.width; x++) {
            if (std::hypot(x + 0.5f - cx, y + 0.5f - cy) <= rim) continue;
            uint32_t& c = p.px[size_t(y) * p.width + x];
            int r = c & 255, g = c >> 8 & 255, b = c >> 16 & 255, a = std::max({r, g, b});
            c = a ? Rgba(r * 255 / a, g * 255 / a, b * 255 / a, a) : 0;
        }
}

void ReadMenu(const std::string& menu, const std::string& sliders, const std::string& sound, Menu& out) {
    const std::pair<const char*, Picture*> wanted[] = {
        {"main background", &out.back}, {"BackgroundTileB", &out.flames}, {"title text", &out.name}, {"title blur3", &out.streak},
        {"title shadowC", &out.outline}, {"ui_border_straight_horiz_blue", &out.bar}, {"ui_vert_slider_blue", &out.knob}};
    hd::Textures found;
    hd::Find(menu, found);
    // the slider's two are among thousands: only the piece that holds them is looked through
    for (const char* name : {"ui_border_straight_horiz_blue", "ui_vert_slider_blue"}) {
        size_t at = sliders.find(name);
        if (at == std::string::npos || at < 12) continue;
        hd::Find(sliders.substr(at - 12, 1 << 14), found);
    }
    for (auto& [key, texture] : found)
        for (auto& [name, picture] : wanted)
            if (picture->px.empty() && texture.name.compare(0, std::strlen(name), name) == 0) *picture = hd::Decode(texture);
    // the game adds these two to what is behind them, so their black does not show
    for (Picture* p : {&out.bar, &out.knob})
        for (uint32_t& c : p->px) {
            int r = c & 255, g = c >> 8 & 255, b = c >> 16 & 255, a = std::max({r, g, b});
            c = a ? Rgba(r * 255 / a, g * 255 / a, b * 255 / a, a) : 0;
        }
    hdaudio::Sound s;
    if (!hdaudio::ReadXvag("menu", sound, s)) return;
    hdaudio::Samples x = hdaudio::Decode(s);
    out.choose = hdaudio::Wav(x, s.rate);
    for (float& v : x) v *= 0.25f;
    out.move = hdaudio::Wav(x, s.rate);
}

}  // namespace

bool ReadXbePicture(const std::string& xbe, const char* section, Picture& out) {
    uint32_t base, count, table;
    if (!Get(xbe, 0x104, base) || !Get(xbe, 0x11C, count) || !Get(xbe, 0x120, table) || count > 256 || table < base) return false;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t row = table - base + i * 56, start, size, name;
        if (!Get(xbe, row + 12, start) || !Get(xbe, row + 16, size) || !Get(xbe, row + 20, name)) return false;
        size_t n = std::strlen(section) + 1;
        if (name < base || name - base > xbe.size() || xbe.size() - (name - base) < n || std::memcmp(&xbe[name - base], section, n)) continue;
        // an XPR0 file: magic, size, header size, then one texture: common, data, lock, format
        uint32_t magic, header, format;
        if (!Get(xbe, start, magic) || !Get(xbe, start + 8, header) || !Get(xbe, start + 24, format) || magic != 0x30525058) return false;
        if ((format >> 8 & 255) != 0x0C) return false;  // DXT1
        int w = 1 << (format >> 20 & 15), h = 1 << (format >> 24 & 15);
        size_t bytes = size_t(w) * h / 2, at = size_t(start) + header;
        if (w < 4 || h < 4 || w > 1024 || h > 1024 || at > xbe.size() || xbe.size() - at < bytes) return false;
        out = {w, h, std::vector<uint32_t>(size_t(w) * h)};
        const uint8_t* data = reinterpret_cast<const uint8_t*>(xbe.data()) + at;
        for (int y = 0; y < h; y += 4)
            for (int x = 0; x < w; x += 4, data += 8) {
                uint32_t block[16];
                Block(data, block);
                for (int k = 0; k < 16; k++) out.px[size_t(y + k / 4) * w + x + k % 4] = block[k];
            }
        return true;
    }
    return false;
}

// 1, name size, name and 0, 92 bytes, u8 line, u16 glyphs, kernings, pages, then a (letter, glyph) pair for each,
// 6 bytes a kerning, 9 bytes a glyph and the pages, 128x64 with a byte a pixel
bool ReadFont(const std::string& d, Font& out) {
    uint32_t name;
    uint8_t line;
    uint16_t glyphs, kernings, pages;
    if (!Get(d, 4, name) || name > 256) return false;
    size_t at = 8 + size_t(name) + 1 + 92;
    if (!Get(d, at, line) || !Get(d, at + 1, glyphs) || !Get(d, at + 3, kernings) || !Get(d, at + 5, pages)) return false;
    at += 7;
    size_t records = at + size_t(glyphs) * 4 + size_t(kernings) * 6, pixels = records + size_t(glyphs) * 9;
    if (!line || d.size() < pixels + size_t(pages) * kPageW * kPageH) return false;
    out = {line, line, {}};
    for (int i = 0; i < glyphs; i++) {
        uint16_t code, index;
        Get(d, at + size_t(i) * 4, code);
        Get(d, at + size_t(i) * 4 + 2, index);
        if (index >= glyphs) return false;
        const uint8_t* r = reinterpret_cast<const uint8_t*>(d.data()) + records + size_t(index) * 9;
        Glyph g{code, int8_t(r[0]), r[1], int8_t(r[4]), r[5], r[2], r[3], {}};
        int page = r[6], x = r[7], y = r[8];
        if (page >= pages || x + g.w > kPageW || y + g.h > kPageH) return false;
        for (int v = 0; v < g.h; v++) {
            const char* from = d.data() + pixels + (size_t(page) * kPageH + y + v) * kPageW + x;
            for (int u = 0; u < g.w; u++) g.alpha.push_back(uint8_t(std::max(uint8_t(from[u]) - 4, 0) * 255 / 251));  // 4 is empty
        }
        if (code == 'E') out.baseline = g.top + g.h;
        out.glyphs.push_back(std::move(g));
    }
    return !out.glyphs.empty();
}

bool Read(const source::Check& good, Look& out, std::string& error) {
    std::string xbe, font, menu, sliders, sound;
    if (good.iso) {
        kernel::Disc disc;
        if (!disc.Open(good.path, error)) return false;
        for (auto [name, to] : {std::pair{"default.xbe", &xbe}, {kFont, &font}, {kMenu, &menu}, {kSliders, &sliders}, {kSound, &sound}}) {
            std::vector<uint8_t> bytes;
            if (disc.Load(name, bytes)) to->assign(bytes.begin(), bytes.end());
        }
    } else {
        ReadFile(good.path / "default.xbe", xbe);
        ReadFile(good.path / kFont, font);
        ReadFile(good.path / kMenu, menu);
        ReadFile(good.path / kSliders, sliders);
        ReadFile(good.path / kSound, sound);
    }
    Look look;
    if (!ReadXbePicture(xbe, "$$XTIMAGE", look.title) || !ReadXbePicture(xbe, "$$XSIMAGE", look.icon)) error = "The game's pictures could not be read.";
    else if (!ReadFont(font, look.font)) error = "The game's font could not be read.";
    else {
        ClearCorners(look.icon);
        ReadMenu(menu, sliders, sound, look.menu);
        out = std::move(look);
        return true;
    }
    return false;
}

Picture Resize(const Picture& p, int width, int height) {
    Picture out{width, height, std::vector<uint32_t>(size_t(width) * height)};
    // the average of what each pixel covers, blended between neighbours when enlarging
    auto weights = [](int from, int to, int i, std::vector<std::pair<int, float>>& w) {
        w.clear();
        float scale = float(from) / to, reach = std::max(scale, 1.0f), mid = (i + 0.5f) * scale, sum = 0;
        for (int k = int(std::floor(mid - reach)); k <= int(std::ceil(mid + reach)); k++) {
            float v = 1 - std::abs(k + 0.5f - mid) / reach;
            if (v <= 0) continue;
            w.push_back({std::clamp(k, 0, from - 1), v});
            sum += v;
        }
        for (auto& e : w) e.second /= sum;
    };
    std::vector<std::pair<int, float>> wx, wy;
    for (int y = 0; y < height; y++) {
        weights(p.height, height, y, wy);
        for (int x = 0; x < width; x++) {
            weights(p.width, width, x, wx);
            float c[4] = {};
            for (auto [v, fv] : wy)
                for (auto [u, fu] : wx) {
                    uint32_t s = p.px[size_t(v) * p.width + u];
                    float a = float(s >> 24) * fv * fu;
                    for (int i = 0; i < 3; i++) c[i] += float(s >> (8 * i) & 255) * a;
                    c[3] += a;
                }
            auto byte = [&](int i) { return int(std::clamp(c[3] > 0 ? c[i] / c[3] : 0.0f, 0.0f, 255.0f) + 0.5f); };
            out.px[size_t(y) * width + x] = Rgba(byte(0), byte(1), byte(2), int(std::min(c[3], 255.0f) + 0.5f));
        }
    }
    return out;
}

fs::path DesktopFolder() {
    PWSTR path = nullptr;
    fs::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &path))) out = path;
    CoTaskMemFree(path);
    return out;
}

bool MakeShortcut(const fs::path& folder, const fs::path& exe_dir, std::string& error) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> file;
    std::error_code ec;
    fs::path exe = exe_dir / L"AlterEchoLauncher.exe", icon = exe_dir / kIconFile;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link));
    if (SUCCEEDED(hr)) hr = link->SetPath(exe.c_str());
    if (SUCCEEDED(hr)) hr = link->SetWorkingDirectory(exe_dir.c_str());
    if (SUCCEEDED(hr) && fs::exists(icon, ec)) hr = link->SetIconLocation(icon.c_str(), 0);
    if (SUCCEEDED(hr)) hr = link.As(&file);
    if (SUCCEEDED(hr)) hr = file->Save((folder / L"Alter Echo.lnk").c_str(), TRUE);
    if (SUCCEEDED(hr)) return true;
    error = "The shortcut could not be made: " + LastErrorText(uint32_t(hr));
    return false;
}

}  // namespace ae::look
