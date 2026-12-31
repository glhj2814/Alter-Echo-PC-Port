#pragma once
// A frame drawn smaller than it is shown brought to that size with AMD's FidelityFX Super Resolution 1 (the upscaling
// setting), the same on every renderer. It needs the picture alone: nothing of how things move, nor of earlier frames
#include "gpu/render_hooks.h"
#include "gpu/shader_builds.h"

namespace gpu {

class Upscaler {
public:
    // shown at w x h, or shown itself when it is off, not smaller, or a pass failed
    Picture* Run(RenderContext& ctx, Picture* shown, float w, float h);
    // has the shaders compiled before the first frame needs them; model: "5_0" or "6_0"
    void Prepare(ShaderBuilds& builds, const char* model);
    // the renderer dropped its pictures
    void Reset() { larger_ = sharp_ = nullptr; }

private:
    bool prepared_ = false;
    Picture* larger_ = nullptr;
    Picture* sharp_ = nullptr;
};

}  // namespace gpu
