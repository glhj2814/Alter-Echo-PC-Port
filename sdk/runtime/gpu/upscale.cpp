#include "gpu/upscale.h"

#include <cmath>
#include <string>

#include "core/log.h"

namespace gpu {

namespace {

// FsrEasuF and FsrRcasF of ffx_fsr1.h (FidelityFX-FSR 1.0) written out for one float version
const char* const kFsr = R"(
/*
Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
*/
cbuffer B : register(b1) { float4 size; float4 opts; };  // from and to; sharpness
Texture2D img : register(t0);
float4 vs(uint id : SV_VertexID) : SV_Position {
    float2 t = float2((id << 1) & 2, id & 2);
    return float4(t * float2(2, -2) + float2(-1, 1), 0, 1);
}
float3 At(int2 p) { return saturate(img.Load(int3(clamp(p, 0, int2(size.xy) - 1), 0)).rgb); }
float Luma2(float3 c) { return c.b * 0.5 + (c.r * 0.5 + c.g); }

void Tap(inout float3 sum, inout float weight, float2 off, float2 dir, float2 len, float lob, float clp, float3 c) {
    float2 v = float2(dot(off, dir), dot(off, float2(-dir.y, dir.x))) * len;
    float d2 = min(dot(v, v), clp);
    float b = 0.4 * d2 - 1, a = lob * d2 - 1;
    float w = (25.0 / 16.0 * b * b - (25.0 / 16.0 - 1)) * a * a;
    sum += c * w;
    weight += w;
}
// a above c, b left, d right, e below
void Edge(inout float2 dir, inout float len, float w, float a, float b, float c, float d, float e) {
    float x = d - b, y = e - a;
    dir += float2(x, y) * w;
    float lx = saturate(abs(x) / max(max(abs(d - c), abs(c - b)), 1e-6));
    float ly = saturate(abs(y) / max(max(abs(e - c), abs(c - a)), 1e-6));
    len += (lx * lx + ly * ly) * w;
}
float4 easu(float4 at : SV_Position) : SV_Target {
    float2 pp = at.xy * size.xy / size.zw - 0.5;
    int2 fp = int2(floor(pp));
    pp -= floor(pp);
    //    b c
    //  e f g h
    //  i j k l
    //    n o
    float3 b = At(fp + int2(0, -1)), c = At(fp + int2(1, -1));
    float3 e = At(fp + int2(-1, 0)), f = At(fp), g = At(fp + int2(1, 0)), h = At(fp + int2(2, 0));
    float3 i = At(fp + int2(-1, 1)), j = At(fp + int2(0, 1)), k = At(fp + int2(1, 1)), l = At(fp + int2(2, 1));
    float3 n = At(fp + int2(0, 2)), o = At(fp + int2(1, 2));
    float bL = Luma2(b), cL = Luma2(c), eL = Luma2(e), fL = Luma2(f), gL = Luma2(g), hL = Luma2(h);
    float iL = Luma2(i), jL = Luma2(j), kL = Luma2(k), lL = Luma2(l), nL = Luma2(n), oL = Luma2(o);
    float2 dir = 0;
    float len = 0;
    Edge(dir, len, (1 - pp.x) * (1 - pp.y), bL, eL, fL, gL, jL);
    Edge(dir, len, pp.x * (1 - pp.y), cL, fL, gL, hL, kL);
    Edge(dir, len, (1 - pp.x) * pp.y, fL, iL, jL, kL, nL);
    Edge(dir, len, pp.x * pp.y, gL, jL, kL, lL, oL);
    float r = dot(dir, dir);
    dir = r < 1.0 / 32768.0 ? float2(1, 0) : dir / sqrt(max(r, 1e-9));
    len *= 0.5;
    len *= len;
    float stretch = dot(dir, dir) / max(abs(dir.x), abs(dir.y));
    float2 len2 = float2(1 + (stretch - 1) * len, 1 - 0.5 * len);
    float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;
    float clp = 1 / lob;
    float3 low = min(min(f, g), min(j, k)), high = max(max(f, g), max(j, k));
    float3 sum = 0;
    float weight = 0;
    Tap(sum, weight, float2(0, -1) - pp, dir, len2, lob, clp, b);
    Tap(sum, weight, float2(1, -1) - pp, dir, len2, lob, clp, c);
    Tap(sum, weight, float2(-1, 1) - pp, dir, len2, lob, clp, i);
    Tap(sum, weight, float2(0, 1) - pp, dir, len2, lob, clp, j);
    Tap(sum, weight, float2(0, 0) - pp, dir, len2, lob, clp, f);
    Tap(sum, weight, float2(-1, 0) - pp, dir, len2, lob, clp, e);
    Tap(sum, weight, float2(1, 1) - pp, dir, len2, lob, clp, k);
    Tap(sum, weight, float2(2, 1) - pp, dir, len2, lob, clp, l);
    Tap(sum, weight, float2(2, 0) - pp, dir, len2, lob, clp, h);
    Tap(sum, weight, float2(1, 0) - pp, dir, len2, lob, clp, g);
    Tap(sum, weight, float2(1, 2) - pp, dir, len2, lob, clp, o);
    Tap(sum, weight, float2(0, 2) - pp, dir, len2, lob, clp, n);
    return float4(clamp(sum / weight, low, high), 1);
}
// sharpens the picture easu made, no further than its neighbours allow
float4 rcas(float4 at : SV_Position) : SV_Target {
    int2 p = int2(at.xy);
    float3 b = At(p + int2(0, -1)), d = At(p + int2(-1, 0)), e = At(p), f = At(p + int2(1, 0)), h = At(p + int2(0, 1));
    float3 low = min(min(b, d), min(f, h)), high = max(max(b, d), max(f, h));
    float3 to_low = min(low, e) / max(4 * high, 1e-5), to_high = (1 - max(high, e)) / min(4 * low - 4, -1e-5);
    float3 lobes = max(-to_low, to_high);
    float lobe = max(-(0.25 - 1.0 / 16.0), min(max(lobes.r, max(lobes.g, lobes.b)), 0)) * opts.x;
    return float4((lobe * (b + d + h + f) + e) / (4 * lobe + 1), 1);
}
)";

constexpr float kSharpness = 0.87f;  // of 1, FSR's strongest: a fifth of a stop less

uint64_t SourceHash() {
    static const uint64_t hash = Hash(kFsr, std::strlen(kFsr));
    return hash;
}

bool On() { return app::Get().upscaling != app::Upscaling::Off && !app::Fsr3(); }

}  // namespace

void Upscaler::Prepare(ShaderBuilds& builds, const char* model) {
    if (prepared_ || !On() || app::Get().render_percent >= 100) return;
    prepared_ = true;
    for (const char* entry : {"vs", "easu", "rcas"}) {
        std::string profile = (std::strcmp(entry, "vs") == 0 ? "vs_" : "ps_") + std::string(model);
        builds.Prepare(builds.Register(kFsr, entry, profile.c_str()));
    }
}

Picture* Upscaler::Run(RenderContext& ctx, Picture* shown, float w, float h) {
    auto drop = [&](Picture*& p) {
        if (p) ctx.ReleasePicture(p);
        p = nullptr;
    };
    const uint32_t tw = uint32_t(std::lround(w)), th = uint32_t(std::lround(h));
    // a pixel or two is rounding, not a smaller picture
    if (!shown || !On() || (shown->w + 2 >= tw && shown->h + 2 >= th)) {
        drop(larger_);
        drop(sharp_);
        return shown;
    }
    auto sized = [&](Picture*& p) {
        if (p && p->w == tw && p->h == th && p->fmt == shown->fmt) return;
        drop(p);
        p = ctx.MakePicture(tw, th, shown->fmt);
    };
    sized(larger_);
    sized(sharp_);
    if (!larger_ || !sharp_) return shown;
    PassInfo p;
    p.hlsl = kFsr;
    p.hash = SourceHash();
    p.ps = "easu";
    p.in[0] = shown;
    const float from[8] = {float(shown->w), float(shown->h), float(tw), float(th)};
    p.constants = from;
    p.bytes = sizeof(from);
    if (!ctx.RunPass(p, *larger_)) return shown;
    p.ps = "rcas";
    p.in[0] = larger_;
    const float same[8] = {float(tw), float(th), float(tw), float(th), kSharpness};
    p.constants = same;
    if (!ctx.RunPass(p, *sharp_)) return larger_;
    LOG_FIRST(1, "upscaling: FSR 1 from %ux%u to %ux%u", shown->w, shown->h, tw, th);
    return sharp_;
}

}  // namespace gpu
