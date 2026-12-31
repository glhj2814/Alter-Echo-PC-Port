// The arithmetic of sdk/runtime/gpu/motion_match.h. Alone:
//   clang++ -std=c++20 -O2 -Isdk/runtime tests/motion_match_test.cpp -o motion_match_test.exe
#include <cstdio>

#include "gpu/motion_match.h"

using namespace gpu::motion;

static int g_failed = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(g_failed++, std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x)))

// a camera at p turned by yaw, over an object at o turned by turn
static Place View(const double p[3], double yaw, const double o[3], double turn) {
    const double c = std::cos(yaw), s = std::sin(yaw), oc = std::cos(turn), os = std::sin(turn);
    const double view[3][3] = {{c * 1.2, 0, -s * 1.2}, {0, 2.1, 0}, {s, 0, c}};
    const double object[3][3] = {{oc, 0, os}, {0, 1, 0}, {-os, 0, oc}};
    Place out;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++)
            for (int k = 0; k < 3; k++) out.m[i][j] += view[i][k] * object[k][j];
        for (int k = 0; k < 3; k++) out.m[i][3] += view[i][k] * (o[k] - p[k]);
    }
    return out;
}

int main() {
    const double from[3] = {10, 20, -30}, to[3] = {12, 21, -27};
    std::vector<Drawn> before, now;
    auto add = [](std::vector<Drawn>& v, uint64_t key, uint32_t count, const Place& p) {
        Drawn d{.key = key, .first = 0, .count = count, .placed = true, .place = p};
        for (auto& r : p.m)
            for (double x : r) d.constants.push_back(float(x));
        v.push_back(d);
    };
    // twenty pieces of the level, two enemies of one mesh that walk, drawn the other way round in the second frame
    for (int i = 0; i < 20; i++) {
        const double o[3] = {i * 40.0 - 300, i % 3 * 5.0, 200 + i * 13.0};
        add(before, 100 + uint64_t(i), 60, View(from, 0.10, o, i));
        add(now, 100 + uint64_t(i), 60, View(to, 0.12, o, i));
    }
    const double a0[3] = {0, 0, 100}, a1[3] = {1, 0, 101}, b0[3] = {80, 0, 150}, b1[3] = {79, 0, 149};
    add(before, 7, 900, View(from, 0.10, a0, 0));
    add(before, 7, 900, View(from, 0.10, b0, 1));
    add(now, 7, 900, View(to, 0.12, b1, 1));
    add(now, 7, 900, View(to, 0.12, a1, 0));
    const double fresh[3] = {500, 0, 300};
    add(now, 8, 50, View(to, 0.12, fresh, 0));
    std::vector<uint32_t> m = Match(before, now);
    CHECK(m[5] == 5 && m[20] == 21 && m[21] == 20 && m[22] == kNew);
    CHECK(!Cut(now, m));
    Place t;
    CHECK(Camera(before, now, m, t));
    // a point of the level, seen by both cameras
    const double o[3] = {30, 5, 260}, zero[3] = {};
    const Place was = View(from, 0.10, o, 0), is = View(to, 0.12, o, 0);
    double p[3], q[3], r[3];
    Apply(is, zero, p);
    Apply(was, zero, q);
    Apply(t, p, r);
    for (int i = 0; i < 3; i++) CHECK(std::fabs(q[i] - r[i]) < 1e-6);
    // nothing in common
    std::vector<Drawn> other;
    add(other, 1, 500, was);
    CHECK(Cut(other, Match(before, other)) && !Camera(before, other, Match(before, other), t));
    CHECK(Cut({}, {}));
    // written to another place each frame: by shape, also where another lay at its place in the last frame
    std::vector<Drawn> one(2), two(2);
    for (int i = 0; i < 2; i++) {
        one[i].count = two[i].count = 50;
        one[i].shape = two[i].shape = 7;
        one[i].constants = two[i].constants = {float(i)};
    }
    one[0].key = 100, one[1].key = 101;
    two[0].key = 101, two[1].key = 200;
    m = Match(one, two);
    CHECK(m[0] == 0 && m[1] == 1);
    // both changed places in memory, and hardly moved
    two[1].key = 100;
    two[0].constants = {1.1f}, two[1].constants = {0.1f};
    one[0].constants = {0}, one[1].constants = {1};
    m = Match(one, two);
    CHECK(m[0] == 1 && m[1] == 0);
    std::swap(two[0].constants, two[1].constants);
    m = Match(one, two);
    CHECK(m[0] == 0 && m[1] == 1);
    two[1].key = 200;
    two[1].count = 51;
    CHECK(Match(one, two)[1] == kNew);
    float sum[2] = {}, j[2];
    for (uint64_t i = 0; i < 18; i++) {
        Jitter(i, Phases(0.67f), j);
        CHECK(std::fabs(j[0]) <= 0.5f && std::fabs(j[1]) <= 0.5f);
        sum[0] += j[0];
        sum[1] += j[1];
    }
    CHECK(Phases(1) == 8 && Phases(0.5f) == 32 && std::fabs(sum[0] / 18) < 0.06f && std::fabs(sum[1] / 18) < 0.06f);
    std::printf(g_failed ? "%d checks failed\n" : "motion_match_test: all passed\n", g_failed);
    return g_failed != 0;
}
