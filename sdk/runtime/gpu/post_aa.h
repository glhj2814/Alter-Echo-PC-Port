#pragma once
// Anti-aliasing over a finished picture (the post_aa setting), the same on every renderer. The game says with
// d3d::Post(gpu::kSceneDone) when its 3D picture is whole and nothing of the display, text or menus is over it yet
#include "gpu/render_hooks.h"
#include "gpu/shader_builds.h"

namespace gpu {

class PostAA {
public:
    // smooths what t holds, a multisampled target's samples all to the same
    void Run(RenderContext& ctx, TargetBase& t);
    // smooths what moves on the picture before an upscaler builds on it: where something was just uncovered there is no
    // earlier frame to smooth it by. motion: pixels since the last frame. Its shaders first, before the first frame
    static void PrepareMoving(ShaderBuilds& builds, const char* model);
    static void Moving(RenderContext& ctx, TargetBase& t, const Picture& motion);
    // has the setting's shaders compiled before the first picture needs them; model: "5_0" or "6_0"
    void Prepare(ShaderBuilds& builds, const char* model);
    // the renderer dropped its pictures
    void Reset();

private:
    app::PostAA prepared_ = app::PostAA::Off;
    bool Smaa(RenderContext& ctx, TargetBase& t, const PassInfo& pass);
    bool Ensure(RenderContext& ctx, uint32_t w, uint32_t h);
    Picture* edges_ = nullptr;
    Picture* weights_ = nullptr;
    Picture* area_ = nullptr;  // SMAA's tables
    Picture* search_ = nullptr;
};

}  // namespace gpu
