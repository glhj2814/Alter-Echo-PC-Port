// The Modern camera behind the player: both axes of the right stick turn it at a speed, the mouse one to one, and it
// stays where it was left until the player walks on. The rules are in orbit_camera.h and come from our Mark of Kri port;
// this file gives them the game's numbers and puts the result into the game's camera object. It is in charge only while
// the game's own walking camera (C5EC0, mode 2 of the object) would be. The gun node, the locked target, the scripts'
// cameras and the movies stay the game's, and with Camera at Original everything does.
//
// The camera object holds two sets of yaw, pitch (65536 a turn), distance, center and eye: at 0x68 the one on screen, at
// 0x90 the one it moves to. C5EC0 finds the point to look at, takes the stick (C5CB0), eases (C7460), looks for walls
// (C1510, which also picks the original's pitch from four fixed ones) and turns the view (C5C30). It still runs, for the
// state it keeps about the player's height and the floor. Its angles, its easing and its walls are replaced.
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>

#include "common/keyboard.h"
#include "common/options.h"
#include "core/log.h"
#include "game/orbit_camera.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

X86_EXTERN_FUNC(__imp__sub_000C20A0);
X86_EXTERN_FUNC(__imp__sub_000C5EC0);
X86_EXTERN_FUNC(__imp__sub_000C5CB0);
X86_EXTERN_FUNC(__imp__sub_000C1F60);
X86_EXTERN_FUNC(__imp__sub_000C1510);
X86_EXTERN_FUNC(__imp__sub_000C5C30);

namespace {

using kernel::R32;
using kernel::W32;
using orbit::V3;

constexpr uint32_t kShown = 0x68, kWanted = 0x90;  // the two sets: yaw and pitch, then distance +4, center +8, eye +0x18
constexpr uint32_t kObject = 8, kPlayer = 0xC, kBody = 0x10, kEye = 0x18, kFov = 0x5C, kLookAt = 0xD0, kNearCorner = 0x138;
constexpr uint32_t kTargetLocked = 0x142, kYawLocked = 0x143, kBlending = 0x15A, kTooNear = 0x1EC;
constexpr uint32_t kPosition = 0x1E0, kForward = 0x220;             // of any object
constexpr uint32_t kFrame = 0x1E8F90, kNear = 0x250DF4;             // seconds, slowed down in no way; the near plane
constexpr uint32_t kAimedAt = 0x1E36F8;                             // the enemy the player's attacks go for, by its number
constexpr uint32_t kObjects = 0x1E94EC, kObjectSize = 0x30C, kObjectCount = 0xFA, kObjectMask = 0x21929C;

constexpr double kUnits = 65536 / (2 * orbit::kPi);
constexpr double kMouse = orbit::Rad(0.05);  // a count
constexpr double kDistances[] = {72, 100, 140};

struct State {
    orbit::Rig rig;
    uint32_t object = 0, frame = 0;       // the camera object and the frame it was last in charge
    uint16_t shown = 0, wanted = 0;       // the yaws it left there
    V3 eye;                               // and the picture's eye
    bool fight = false;
    double said = 0;
} g;
uint32_t g_frame = 0;
bool g_modern = false;  // this frame's camera is ours
bool g_seed = false, g_blend = false, g_center = false;
V3 g_pivot;

float RF(uint32_t a) { return std::bit_cast<float>(R32(a)); }
void WF(uint32_t a, double f) { W32(a, std::bit_cast<uint32_t>(float(f))); }
V3 RV(uint32_t a) { return {RF(a), RF(a + 4), RF(a + 8)}; }
void WV(uint32_t a, V3 v) { WF(a, v.x), WF(a + 4, v.y), WF(a + 8, v.z), WF(a + 12, 1); }
uint8_t R8(uint32_t a) { return *static_cast<uint8_t*>(kernel::HostPtr(a)); }
uint16_t R16(uint32_t a) { return uint16_t(R32(a & ~3u) >> (a & 2) * 8); }
uint16_t Units(double angle) { return uint16_t(std::llround(angle * kUnits)); }
double Angle(uint16_t units) { return int16_t(units) / kUnits; }

void Method(X86Context& ctx, uint32_t fn, uint32_t self, std::initializer_list<uint32_t> args) {
    uint32_t ecx = ctx.ecx;
    ctx.ecx = self;
    kernel::CallGuest(ctx, fn, args);
    ctx.ecx = ecx;
}

// The game's own ray against the level and what stands in it, as thick as the near edges of the picture
struct Ray {
    X86Context& ctx;
    uint32_t cam;
    bool operator()(V3 from, V3 to, double& free) {
        constexpr uint32_t kResult = 0x2A8;
        const uint32_t esp = ctx.esp, a = (esp - kResult - 0x60) & ~15u, b = a + 16, skip = b + 16, result = skip + 16;
        if (orbit::Length(to - from) < 0.01) return false;
        ctx.esp = a;
        WV(a, from);
        WV(b, to);
        const uint32_t player = R32(R32(cam + kPlayer) + 4);
        W32(skip, player);
        W32(skip + 4, R32(R32(cam + kObject) + 4));
        W32(skip + 8, ~0u);
        W32(result + 0x2A0, result + 0x40);  // where the first eight things hit go
        W32(result + 0x2A4, 8);
        kernel::CallGuest(ctx, 0x81B00, {a, b, player, R32(cam + kNearCorner), skip, 0x8025, result, 0x10});
        const bool hit = ctx.eax != 0;
        if (hit) free = orbit::Length(RV(result) - from);
        ctx.esp = esp;
        // it also tells of things only touched, which leave the way free to the end
        return hit && free < orbit::Length(to - from) - 0.01;
    }
};

uint32_t Enemy() {  // the one in the fight, 0 for none
    const uint32_t id = R32(kAimedAt), i = id & R32(kObjectMask), object = kObjects + i * kObjectSize;
    constexpr uint32_t kFighter = 0x180;  // one of them, and hostile
    return i < kObjectCount && R32(object + 4) == id && (R32(object + 0x18) & kFighter) == kFighter ? object : 0;
}

void Update(X86Context& ctx, uint32_t cam) {
    const keyboard::Look look = keyboard::TakeLook();
    const uint32_t player = R32(cam + kPlayer), picture = R32(cam + kObject), body = R32(cam + kBody);
    // the scaled step tells a game that stands still, the camera itself keeps to real time
    const bool still = !(RF(0x1E8F94) > 0);
    orbit::In in;
    in.dt = still ? 0 : std::clamp(double(RF(kFrame)), 0.0, 0.1);
    in.pivot = g_pivot;
    in.facing = std::atan2(RF(player + kForward), RF(player + kForward + 8));
    if (body) in.speed = orbit::Flat(RV(body + 0x20));
    in.distance = kDistances[std::min<uint32_t>(pc::g_camera_distance, 2)];
    in.seed = g_seed;
    in.blend = g_blend;
    in.eye = RV(picture + kPosition);
    in.to = in.eye + RV(picture + kForward) * orbit::Length(in.eye - in.pivot);
    in.yaw = Angle(R16(cam + kShown));
    in.pitch = Angle(R16(cam + kShown + 2));
    in.center = g_center;
    in.center_yaw = Angle(R16(cam + kWanted));
    if (!still) {
        in.stick_x = look.x * pc::g_camera_speed / 100;
        in.stick_y = look.y * pc::g_camera_speed_y / 100;
        if (!g_seed) {  // what the mouse did before is not for this camera
            in.mouse_x = look.mouse_x * kMouse * pc::g_mouse_speed / 100;
            in.mouse_y = look.mouse_y * kMouse * pc::g_mouse_speed / 100;
        }
    }
    if (const uint32_t enemy = Enemy()) {
        in.target = RV(enemy + kPosition);
        // the game takes aim by itself at whoever comes near, so a fight is one with somebody within reach
        const V3 to = in.target - in.pivot;
        in.fight = orbit::Length(to) < (g.fight ? 300 : 200);
        if (body && in.speed > 42) in.leaving = RF(body + 0x20) * to.x + RF(body + 0x28) * to.z < 0;
    }
    g.fight = in.fight;
    Ray ray{ctx, cam};
    const orbit::Out out = g.rig.Step(in, ray);

    const V3 pivot = g.rig.Pivot(), arm = out.eye - pivot;
    g.shown = Units(std::atan2(arm.x, arm.z));
    g.wanted = Units(g.rig.Yaw());
    for (uint32_t set : {cam + kShown, cam + kWanted}) {
        const bool shown = set == cam + kShown;
        const double pitch = shown ? std::atan2(arm.y, orbit::Flat(arm)) : g.rig.Pitch();
        W32(set, (shown ? g.shown : g.wanted) | uint32_t(Units(pitch)) << 16);
        WF(set + 4, shown ? orbit::Length(arm) : in.distance);
        WV(set + 8, pivot);
    }
    WV(cam + kShown + 0x18, out.eye);
    WV(cam + kEye, out.eye);
    WV(cam + kLookAt, out.to);
    W32(cam + kTooNear, 0);
    g.object = cam;
    g.frame = g_frame;
    g.eye = out.eye;

    static const bool log = std::getenv("ALTERECHO_LOG_CAMERA") != nullptr;
    if (g_seed && log) LOGR("camera: modern, %s", g_blend ? "from the picture before" : "at once");
    if (log && (g.said += in.dt) >= 0.1) {
        g.said = 0;
        LOGR("camera: yaw %.2f pitch %.2f reach %.1f idle %.1f fight %d dt %.4f", g.rig.Yaw() / orbit::Rad(1),
             g.rig.Pitch() / orbit::Rad(1), g.rig.Reach(), g.rig.Idle(), in.fight, in.dt);
    }
}

}  // namespace

X86_FUNC(sub_000C20A0) {  // thiscall: the camera, each frame, whichever it is
    g_frame++;
    __imp__sub_000C20A0(ctx, base);
}

X86_FUNC(sub_000C5EC0) {  // thiscall (step): the walking camera
    const uint32_t cam = ctx.ecx;
    if (pc::g_modern_camera && pc::g_field_of_view != pc::kUsualView) {
        float view = RF(cam + kFov) * float(pc::g_field_of_view) / float(pc::kUsualView);
        WF(cam + kFov, view);
        Method(ctx, 0xC0750, cam, {std::bit_cast<uint32_t>(view), R32(kNear), 0});
    }
    g_modern = pc::g_modern_camera && !R8(cam + kTargetLocked) && !R8(cam + kYawLocked);
    if (g_modern) {
        g_seed = g.object != cam || g_frame - g.frame != 1;
        g_blend = g_center = false;
        if (g_seed) {
            // The game goes from the picture before to where C5770 put this camera, straight and in a second; from near
            // the player it goes around him instead. From a far one the game's way stays, and a cut stays a cut.
            const uint32_t picture = R32(cam + kObject);
            const V3 eye = RV(picture + kPosition), player = RV(R32(cam + kPlayer) + kPosition);
            const bool near = orbit::Length(eye - player) < 300;
            if (R8(cam + kBlending)) {
                if ((g_blend = near)) *static_cast<uint8_t*>(kernel::HostPtr(cam + kBlending)) = 0;
            } else {
                g_blend = near && orbit::Length(eye - RV(cam + kShown + 0x18)) < 5;  // the locked target's camera
            }
        } else if (R16(cam + kShown) != g.shown || orbit::Length(RV(R32(cam + kObject) + kPosition) - g.eye) > 25) {
            g_seed = true;  // a script has put it behind the player at once, or a cutscene has ended
        } else if (R16(cam + kWanted) != g.wanted) {
            g_center = true;  // the D-pad (C1A50)
        }
    }
    __imp__sub_000C5EC0(ctx, base);
    g_modern = false;
}

X86_FUNC(sub_000C1F60) {  // thiscall (float* from, float* up, float* result): the point above the player, below ceilings
    const uint32_t result = R32(ctx.esp + 12);
    __imp__sub_000C1F60(ctx, base);
    if (g_modern) g_pivot = RV(result);
}

X86_FUNC(sub_000C5CB0) {  // thiscall (step, target): the angles it aims for
    if (!g_modern) return __imp__sub_000C5CB0(ctx, base);
    ctx.esp += 12;  // its return address and two arguments
}

X86_FUNC(sub_000C1510) {  // thiscall: walls
    if (!g_modern) return __imp__sub_000C1510(ctx, base);
    ctx.esp += 4;
}

X86_FUNC(sub_000C5C30) {  // thiscall: turns the view to what it looks at, no faster than so much a second
    if (!g_modern) return __imp__sub_000C5C30(ctx, base);
    const uint32_t cam = ctx.ecx, esp = ctx.esp;
    Update(ctx, cam);
    ctx.esp = esp - 0x40;
    const uint32_t limits = ctx.esp;
    const float kAtOnce[] = {1e7f, 1e7f, 0.001f, 0.001f};  // acceleration, speed, where it slows down, slowest
    for (int i = 0; i < 4; i++) WF(limits + i * 4, kAtOnce[i]);
    W32(limits + 16, 0);
    Method(ctx, 0xC0E80, cam, {cam + kLookAt, limits, limits});
    ctx.esp = esp + 4;
}
