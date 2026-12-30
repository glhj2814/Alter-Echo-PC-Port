// The Modern camera's rules without the game. Prints the numbers and fails on what must hold at every frame rate.
//   clang++ -std=c++20 -O2 -Isrc tests/orbit_camera_test.cpp -o orbit_camera_test.exe
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "game/orbit_camera.h"

using namespace orbit;

namespace {
int g_failed = 0;
void Check(bool ok, const char* what, double value) {
    std::printf("%s  %s: %.3f\n", ok ? "ok  " : "FAIL", what, value);
    g_failed += !ok;
}
bool Near(double a, double b, double by) { return std::abs(a - b) <= by; }
auto kOpen = [](V3, V3, double&) { return false; };
In Start(double yaw = kPi) {
    In in;
    in.seed = true;
    in.yaw = yaw;
    in.pitch = in.rest;
    return in;
}
double Degrees(double a) { return a / Rad(1); }
}  // namespace

int main() {
    const int kRates[] = {30, 60, 144, 240};
    std::vector<double> turned, stopped, drifted, reach;
    for (int fps : kRates) {
        std::printf("-- %d fps\n", fps);
        const double dt = 1.0 / fps;
        {  // full stick right for half a second, then nothing
            Rig rig;
            In in = Start();
            in.dt = dt;
            rig.Step(in, kOpen);
            in.seed = false;
            in.stick_x = 1;
            double up = 0, down = 0;
            const int n = fps / 2;
            for (int i = 1; i <= n; i++) {
                rig.Step(in, kOpen);
                if (!up && rig.YawRate() >= 0.9 * Rig::kYawSpeed) up = i * dt;
            }
            Check(Near(Degrees(rig.YawRate()), 200, 0.1), "full stick, degrees a second", Degrees(rig.YawRate()));
            Check(up <= 0.104 + dt, "seconds to 90 % speed", up);
            turned.push_back(Degrees(Wrap(kPi - rig.Yaw())));
            in.stick_x = 0;
            for (int i = 1; i <= n; i++) {
                rig.Step(in, kOpen);
                if (!down && rig.YawRate() <= 0.1 * Rig::kYawSpeed) down = i * dt;
            }
            Check(down <= 0.070 + dt, "seconds to 10 % after letting go", down);
            stopped.push_back(Degrees(Wrap(kPi - rig.Yaw())));
        }
        {  // running straight: how far the player gets ahead, and the turn in behind him
            Rig rig;
            In in = Start(Rad(90));
            in.dt = dt;
            in.speed = 300;
            rig.Step(in, kOpen);
            in.seed = false;
            double first = 0;
            for (int i = 1; i <= 6 * fps; i++) {
                in.pivot.z = 300 * i * dt;
                rig.Step(in, kOpen);
                if (!first && Near(rig.Yaw(), Rad(90), Rad(0.05)) == false) first = i * dt;
            }
            Check(Near(Length(in.pivot - rig.Pivot()), 18, 0.2), "running, units behind him", Length(in.pivot - rig.Pivot()));
            Check(first > 1.16 && first < 1.3, "seconds until it turns in", first);
            drifted.push_back(Degrees(rig.Yaw()));
        }
        {  // the mouse is an angle, and afterwards it stays
            Rig rig;
            In in = Start(Rad(90));
            in.dt = dt;
            rig.Step(in, kOpen);
            in.seed = false;
            in.mouse_x = Rad(30);
            rig.Step(in, kOpen);
            Check(Near(Degrees(rig.Yaw()), 60, 0.001), "mouse 30 degrees at once, yaw", Degrees(rig.Yaw()));
            in.mouse_x = 0;
            in.speed = 300;
            for (int i = 0; i < 5 * fps; i++) rig.Step(in, kOpen);
            Check(Near(Degrees(rig.Yaw()), 60, 0.001), "five seconds of running later, yaw", Degrees(rig.Yaw()));
        }
        {  // a wall 40 units behind the player for a second: in at once, out slowly
            Rig rig;
            In in = Start();
            in.dt = dt;
            rig.Step(in, kOpen);
            in.seed = false;
            auto wall = [](V3 from, V3 to, double& free) {
                free = Length(to - from) * 40 / std::max(std::abs(to.z - from.z), 1e-6);
                return std::abs(to.z - from.z) > 40;
            };
            const Out out = rig.Step(in, wall);
            Check(std::abs(out.eye.z) <= 40.001, "wall at 40, the eye in the same picture", std::abs(out.eye.z));
            for (int i = 0; i < fps; i++) rig.Step(in, wall);
            for (int i = 0; i < int(0.1 * fps); i++) rig.Step(in, kOpen);
            Check(rig.Reach() < 60, "0.1 s after the wall, on its way out, reach", rig.Reach());
            for (int i = 0; i < int(0.4 * fps); i++) rig.Step(in, kOpen);
            reach.push_back(rig.Reach());
            for (int i = 0; i < 3 * fps; i++) rig.Step(in, kOpen);
            Check(Near(rig.Reach(), 100, 0.01), "3.5 s after it, reach", rig.Reach());
        }
        {  // the player's back to a wall: the camera goes over him, not into his head
            Rig rig;
            In in = Start();
            in.dt = dt;
            auto wall = [](V3 from, V3 to, double& free) {
                free = Length(to - from) * 8 / std::max(std::abs(to.z - from.z), 1e-6);
                return std::abs(to.z - from.z) > 8;
            };
            Out out = rig.Step(in, wall);
            in.seed = false;
            for (int i = 0; i < fps; i++) out = rig.Step(in, wall);
            Check(std::abs(out.eye.z) <= 8.001 && Length(out.eye - in.pivot) > 30, "wall at 8, distance to the player",
                  Length(out.eye - in.pivot));
        }
        {  // from another camera on the far side: around the player at his distance, never across
            Rig rig;
            In in = Start(0);
            in.dt = dt;
            in.blend = true;
            in.eye = {0, 20, -100};
            double nearest = 1e9, step = 0;
            V3 was = in.eye;
            for (int i = 0; i < fps; i++) {
                const Out out = rig.Step(in, kOpen);
                in.seed = false;
                nearest = std::min(nearest, Length(out.eye - in.pivot));
                step = std::max(step, Length(out.eye - was) / dt);
                was = out.eye;
            }
            Check(nearest > 95, "blend from the far side, nearest to him", nearest);
            Check(Near(Degrees(rig.Yaw()), 0, 0.001), "and it ends behind him", Degrees(rig.Yaw()));
        }
        {  // an enemy beside the picture, the stick free
            Rig rig;
            In in = Start();
            in.dt = dt;
            rig.Step(in, kOpen);
            in.seed = false;
            in.fight = true;
            in.target = {150, 0, 0};
            for (int i = 0; i < 3 * fps; i++) rig.Step(in, kOpen);
            const V3 eye = rig.Pivot() + Direction(rig.Yaw(), rig.Pitch()) * 100, to = in.target - eye;
            const double off = std::abs(Degrees(Wrap(std::atan2(to.x, to.z) - rig.Yaw() - kPi)));
            Check(off < 25, "an enemy at the side after 3 s, degrees off the middle", off);
        }
        {  // no time passes: nothing moves
            Rig rig;
            In in = Start();
            rig.Step(in, kOpen);
            in.seed = false;
            in.dt = 0;
            in.stick_x = 1;
            in.pivot.x = 5;
            const Out out = rig.Step(in, kOpen);
            Check(Length(out.eye - (Direction(kPi, in.rest) * 100)) < 1e-6, "paused, moved by", Length(out.to));
        }
    }
    auto same = [](const std::vector<double>& v, double by, const char* what) {
        const auto [low, high] = std::minmax_element(v.begin(), v.end());
        Check(*high - *low <= by, what, *high - *low);
    };
    std::printf("-- 30 to 240 fps apart\n");
    same(turned, 0.01, "half a second of stick, degrees");
    same(stopped, 0.2, "and after letting go");
    same(drifted, 1.0, "six seconds of running");
    same(reach, 1.5, "half a second after a wall, units");
    std::printf(g_failed ? "%d failed\n" : "all passed\n", g_failed);
    return g_failed != 0;
}
