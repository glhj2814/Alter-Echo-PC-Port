#pragma once
// Which draw of the last frame a draw is, and how the camera moved between the two: the arithmetic of motion.cpp, without
// a renderer, so that tests/motion_match_test.cpp can run it
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace gpu::motion {

// takes a place to the picture: x and y in clip coordinates and the distance ahead, w. Each row a direction and a shift
struct Place {
    double m[3][4] = {};
};

struct Drawn {
    uint64_t key = 0;               // the same for the same mesh in the next frame
    uint64_t shape = 0;             // the same for a mesh the title writes elsewhere each frame, 0 unknown
    uint32_t first = 0, count = 0;  // of its vertices in the frame's
    bool placed = false;            // place is known
    Place place;
    std::vector<float> constants;   // the vertex program's, to tell several of one mesh apart
};

constexpr uint32_t kNew = UINT32_MAX;  // not in the last frame

// past enough it stops counting
inline double Apart(const std::vector<float>& a, const std::vector<float>& b, double enough = INFINITY) {
    double sum = 0;
    for (size_t i = 0, n = std::min(a.size(), b.size()); i < n && sum < enough; i++) {
        const double d = double(a[i]) - b[i];
        if (std::isfinite(d)) sum += d * d;
    }
    return sum;
}

// the draws of now that have none yet, by one of Drawn's names for a mesh
inline void MatchBy(uint64_t Drawn::*name, const std::vector<Drawn>& before, const std::vector<Drawn>& now,
                    std::vector<uint32_t>& out) {
    std::vector<bool> taken(before.size());
    for (uint32_t m : out)
        if (m != kNew) taken[m] = true;
    std::unordered_map<uint64_t, std::vector<uint32_t>> by_name;
    for (uint32_t i = 0; i < before.size(); i++)
        if (!taken[i] && before[i].*name) by_name[before[i].*name].push_back(i);
    for (uint32_t i = 0; i < now.size(); i++) {
        auto it = by_name.find(now[i].*name);
        if (out[i] != kNew || it == by_name.end()) continue;
        std::vector<uint32_t>& left = it->second;
        size_t best = left.size();
        double least = 0;
        for (size_t j = 0; j < left.size(); j++) {
            const Drawn& b = before[left[j]];
            if (b.count != now[i].count) continue;
            const double d = left.size() == 1 ? 0 : Apart(b.constants, now[i].constants);
            if (best == left.size() || d < least) {
                best = j;
                least = d;
            }
        }
        if (best == left.size()) continue;
        out[i] = left[best];
        left.erase(left.begin() + ptrdiff_t(best));
    }
}

// a mesh written elsewhere each frame can lie where another one lay in the last: such a pair by key is taken apart when a
// mesh of the same shape was far nearer, so that two alike enemies don't move to each other's places
inline void DropSwapped(const std::vector<Drawn>& before, const std::vector<Drawn>& now, std::vector<uint32_t>& out) {
    constexpr double kFarNearer = 1.0 / 16;  // of the distance squared
    std::unordered_map<uint64_t, std::vector<uint32_t>> by_shape;
    for (uint32_t i = 0; i < before.size(); i++)
        if (before[i].shape) by_shape[before[i].shape].push_back(i);
    for (uint32_t i = 0; i < now.size(); i++) {
        if (out[i] == kNew || !now[i].shape) continue;
        const double enough = Apart(before[out[i]].constants, now[i].constants) * kFarNearer;
        for (uint32_t j : by_shape[now[i].shape]) {
            const Drawn& b = before[j];
            if (b.key == now[i].key || b.count != now[i].count || !(Apart(b.constants, now[i].constants, enough) < enough)) continue;
            out[i] = kNew;
            break;
        }
    }
}

// for each draw of now the one of before that shows the same mesh, the nearest of several, each taken once
inline std::vector<uint32_t> Match(const std::vector<Drawn>& before, const std::vector<Drawn>& now) {
    std::vector<uint32_t> out(now.size(), kNew);
    MatchBy(&Drawn::key, before, now, out);
    DropSwapped(before, now, out);
    MatchBy(&Drawn::shape, before, now, out);
    return out;
}

// b after the inverse of a: from a's picture to b's; false when a has no inverse
inline bool Between(const Place& a, const Place& b, Place& out) {
    const auto& m = a.m;
    double c[3][3];
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            const int p = (j + 1) % 3, q = (j + 2) % 3, r = (i + 1) % 3, s = (i + 2) % 3;
            c[i][j] = m[p][r] * m[q][s] - m[p][s] * m[q][r];  // cofactor of (j, i)
        }
    }
    const double det = m[0][0] * c[0][0] + m[0][1] * c[1][0] + m[0][2] * c[2][0];
    double size = 1;
    for (int i = 0; i < 3; i++) size *= std::sqrt(m[i][0] * m[i][0] + m[i][1] * m[i][1] + m[i][2] * m[i][2]);
    if (!(std::fabs(det) > size * 1e-6)) return false;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            out.m[i][j] = 0;
            for (int k = 0; k < 3; k++) out.m[i][j] += b.m[i][k] * c[k][j] / det;
        }
        out.m[i][3] = b.m[i][3];
        for (int j = 0; j < 3; j++) out.m[i][3] -= out.m[i][j] * m[j][3];
    }
    return true;
}

// x, y and w of where p was
inline void Apply(const Place& t, const double p[3], double out[3]) {
    for (int i = 0; i < 3; i++) out[i] = t.m[i][0] * p[0] + t.m[i][1] * p[1] + t.m[i][2] * p[2] + t.m[i][3];
}

// how the level's picture moved from now to before: what most of the draws that are in both agree on, since most of
// them stand still. Weighed by their vertices. False when none is in both
inline bool Camera(const std::vector<Drawn>& before, const std::vector<Drawn>& now, const std::vector<uint32_t>& match,
                   Place& out) {
    constexpr size_t kMost = 96;
    constexpr double kSame = 5e-4;  // of the picture's half width, at some places near and far
    constexpr double kProbes[4][3] = {{0, 0, 100}, {60, -40, 120}, {-300, 200, 500}, {1500, 900, 3000}};
    struct Vote {
        Place t;
        double at[4][2];
        uint64_t weight;
    };
    std::vector<Vote> votes;
    // the largest say most and there may be hundreds
    std::vector<uint32_t> order;
    for (uint32_t i = 0; i < now.size(); i++)
        if (match[i] != kNew && now[i].placed && before[match[i]].placed) order.push_back(i);
    std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return now[a].count > now[b].count; });
    if (order.size() > kMost) order.resize(kMost);
    for (uint32_t i : order) {
        Vote v{};
        if (!Between(now[i].place, before[match[i]].place, v.t)) continue;
        bool ok = true;
        for (int k = 0; k < 4; k++) {
            double p[3];
            Apply(v.t, kProbes[k], p);
            ok = ok && p[2] > 1e-3;
            v.at[k][0] = p[0] / p[2];
            v.at[k][1] = p[1] / p[2];
        }
        if (!ok) continue;
        v.weight = now[i].count;
        auto same = std::find_if(votes.begin(), votes.end(), [&](const Vote& o) {
            for (int k = 0; k < 4; k++)
                if (std::fabs(o.at[k][0] - v.at[k][0]) > kSame || std::fabs(o.at[k][1] - v.at[k][1]) > kSame) return false;
            return true;
        });
        if (same != votes.end()) same->weight += v.weight;
        else votes.push_back(v);
    }
    if (votes.empty()) return false;
    out = std::max_element(votes.begin(), votes.end(), [](const Vote& a, const Vote& b) { return a.weight < b.weight; })->t;
    return true;
}

// a cut to another view or level: hardly a vertex is of a draw the last frame had
inline bool Cut(const std::vector<Drawn>& now, const std::vector<uint32_t>& match) {
    uint64_t all = 0, known = 0;
    for (size_t i = 0; i < now.size(); i++) {
        all += now[i].count;
        if (match[i] != kNew) known += now[i].count;
    }
    return known * 4 < all || !all;
}

// Halton's sequence in bases 2 and 3, from -0.5 to 0.5: where in its pixel the frame's samples lie
inline void Jitter(uint64_t frame, uint32_t phases, float out[2]) {
    const uint32_t bases[2] = {2, 3};
    for (int i = 0; i < 2; i++) {
        double f = 1, r = 0;
        for (uint64_t n = frame % std::max(phases, 1u) + 1; n; n /= bases[i]) {
            f /= bases[i];
            r += f * double(n % bases[i]);
        }
        out[i] = float(r - 0.5);
    }
}
// more places the fewer pixels are drawn for each shown
inline uint32_t Phases(float drawn_of_shown) {
    return uint32_t(std::ceil(8 / std::max(drawn_of_shown * drawn_of_shown, 0.01f)));
}

}  // namespace gpu::motion
