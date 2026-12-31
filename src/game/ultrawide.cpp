// Play and story scenes over the whole of a screen wider than 16:9. The game has a widescreen view of its own, 16:9,
// taken at the start when the console says that the television is wide. While the 3D picture is drawn, the projection and the two frustums that leave out what is not in view are
// widened from there, as high as before. Everything after it, the display, texts, radio pictures and markers, is drawn
// for 16:9 again and the renderer makes it narrower around the middle (gpu::kWideFrame), which puts what follows a thing
// in the picture on that thing. Films and the menus outside a level stay 16:9 with black at their sides.
#include "game/ultrawide.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>

#include "app/app.h"
#include "common/options.h"
#include "gpu/backend.h"
#include "kernel/kernel.h"
#include "xdk/d3d8.h"
#include "xdk/hle.h"

using kernel::R32;
using kernel::W32;

namespace {

constexpr float kWide = 16.0f / 9.0f;
constexpr float kLeast = 1.85f;  // up to it 16:9 fills the screen well enough
constexpr float kMost = 3.6f;    // 32:9 and a little
constexpr double kHalfDegree = 3.14159265358979323846 / 360;

constexpr uint32_t kRenderer = 0x265360;                   // its object
constexpr uint32_t kShape = 0x13C4, kWideView = 0x13CD;     // in it: the frame's height over its width, the view is 16:9
constexpr uint32_t kFilm = 0x1E4A7C;                       // not 0 while a film plays over the level
constexpr uint32_t kState = 0x1E7BF0, kPaused = 0x15;      // the page the game is on

std::atomic<bool> g_wide_view{true};  // false after a start on a 4:3 screen
float g_scene = 0;  // what the 3D picture being drawn is widened to, 0 for the game's own view

float F(uint32_t va) { return std::bit_cast<float>(R32(va)); }
void WF(uint32_t va, float v) { W32(va, std::bit_cast<uint32_t>(v)); }

float ScreenAspect() {
    app::Mode m = app::CachedOutput();
    return m.height ? float(m.width) / float(m.height) : kWide;
}

bool On() { return g_wide_view && ultrawide::Wanted(); }

// a view across of so many degrees at 16:9 to the one of the wider picture that is as high
float Across(float degrees) {
    return float(std::atan(std::tan(degrees * kHalfDegree) * g_scene / kWide) / kHalfDegree);
}

void Shape(float aspect) {
    const uint32_t renderer = R32(kRenderer);
    if (!renderer) return;
    WF(renderer + kShape, 1 / aspect);
}

void Flat() {
    const float narrower = kWide / pc::FrameAspect();
    d3d::Post(gpu::kWideFrame, &narrower, 1);
}

}  // namespace

namespace pc {

float FrameAspect() {
    if (On()) return std::min(ScreenAspect(), kMost);
    return app::Widescreen() ? kWide : 4.0f / 3.0f;
}

float MenuAspect() { return std::min(app::FrameAspect(), kWide); }

}  // namespace pc

namespace ultrawide {

bool Wanted() { return pc::g_ultrawide && ScreenAspect() > kLeast; }

void SceneDone() {
    if (!g_scene) return;
    g_scene = 0;
    Shape(kWide);
    Flat();
}

void FrameBegun() {
    if (On() && R32(kState) == kPaused) Flat();
}

}  // namespace ultrawide

// a frame of a level: play and story scenes
X86_EXTERN_FUNC(__imp__sub_0002CEC0);
X86_FUNC(sub_0002CEC0) {
    if (const uint32_t renderer = R32(kRenderer)) g_wide_view = *static_cast<uint8_t*>(kernel::HostPtr(renderer + kWideView)) != 0;
    if (On() && !R32(kFilm)) {
        g_scene = pc::FrameAspect();
        Shape(g_scene);
        const float as_it_is = 0;
        d3d::Post(gpu::kWideFrame, &as_it_is, 1);
    }
    __imp__sub_0002CEC0(ctx, base);
    ultrawide::SceneDone();  // a frame that went to the pause page instead draws no picture
}

// thiscall (degrees across, height over width, near, far, float* out): the projection. Others than the frame's, such as
// a mirror's, have shapes of their own
X86_EXTERN_FUNC(__imp__sub_0005C430);
X86_FUNC(sub_0005C430) {
    if (g_scene && F(ctx.esp + 8) == 1 / g_scene) WF(ctx.esp + 4, Across(F(ctx.esp + 4)));
    __imp__sub_0005C430(ctx, base);
}

// thiscall (eye, axes, degrees across, near, far, .., .., height over width): what puts points on the screen
X86_EXTERN_FUNC(__imp__sub_00059CD0);
X86_FUNC(sub_00059CD0) {
    if (g_scene && F(ctx.esp + 0x20) == 1 / g_scene) WF(ctx.esp + 0xC, Across(F(ctx.esp + 0xC)));
    __imp__sub_00059CD0(ctx, base);
}

// (eye, axes, degrees across, degrees down, distance): the frustum the level's parts and the characters are looked up in.
// The caller has the degrees down from those across and the shape, by a rule of three
X86_EXTERN_FUNC(__imp__sub_000E2380);
X86_FUNC(sub_000E2380) {
    if (g_scene) {
        WF(ctx.esp + 0xC, Across(F(ctx.esp + 0xC)));
        WF(ctx.esp + 0x10, F(ctx.esp + 0x10) * g_scene / kWide);
    }
    __imp__sub_000E2380(ctx, base);
}

// (out, eye, axes, degrees across, near, width over height): the one for the particles' blocks, which divides the degrees
X86_EXTERN_FUNC(__imp__sub_000BA250);
X86_FUNC(sub_000BA250) {
    if (g_scene) {
        const float before = F(ctx.esp + 0x10), after = Across(before);
        WF(ctx.esp + 0x10, after);
        WF(ctx.esp + 0x18, F(ctx.esp + 0x18) * after / before);
    }
    __imp__sub_000BA250(ctx, base);
}
