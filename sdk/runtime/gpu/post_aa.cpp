#include "gpu/post_aa.h"

#include <string>

#include "core/log.h"
#include "gpu/smaa/AreaTex.h"
#include "gpu/smaa/SearchTex.h"
#include "gpu/smaa/smaa_hlsl.h"

namespace gpu {

namespace {

// size: 1 / width, 1 / height, width, height
const char* const kHead = R"(
cbuffer B : register(b1) { float4 size; };
Texture2D t0 : register(t0);
Texture2D t1 : register(t1);
Texture2D t2 : register(t2);
SamplerState ls : register(s0);
SamplerState ps : register(s1);
void Triangle(uint id, out float4 pos, out float2 uv) {
    uv = float2((id << 1) & 2, id & 2);
    pos = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}
)";

// Fast approximate antialiasing after Timothy Lottes' description of it: where the brightness of the pixels around one
// differs, the edge through it is followed both ways, and the pixel takes as much of the one across the edge as the
// edge's slope there covers. A single bright or dark pixel is blended with those around it.
const char* const kFxaa = R"(
struct O { float4 p : SV_Position; float2 uv : TEXCOORD0; };
O vs(uint id : SV_VertexID) { O o; Triangle(id, o.p, o.uv); return o; }
static const float kLeast = 0.03;     // contrast that counts as an edge
static const float kShare = 0.125;    // and its share of the brightest pixel there
static const float kSingle = 0.5;     // how much of a lone pixel is blended away
static const int kSteps = 12;
static const float kStride[12] = {1, 1, 1, 1, 1, 1.5, 2, 2, 2, 2, 4, 8};
float Light(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }
float At(float2 uv) { return Light(t0.SampleLevel(ls, uv, 0).rgb); }
float4 psmain(O i) : SV_Target {
    float2 uv = i.uv, px = size.xy;
    float4 colour = t0.SampleLevel(ps, uv, 0);
    float m = Light(colour.rgb);
    float n = At(uv + float2(0, -px.y)), s = At(uv + float2(0, px.y));
    float w = At(uv + float2(-px.x, 0)), e = At(uv + float2(px.x, 0));
    float top = max(m, max(max(n, s), max(w, e))), low = min(m, min(min(n, s), min(w, e)));
    float range = top - low;
    if (range < max(kLeast, top * kShare)) return colour;
    float nw = At(uv - px), se = At(uv + px);
    float ne = At(uv + float2(px.x, -px.y)), sw = At(uv + float2(-px.x, px.y));
    float across = abs(nw + ne - 2 * n) + 2 * abs(w + e - 2 * m) + abs(sw + se - 2 * s);
    float down = abs(nw + sw - 2 * w) + 2 * abs(n + s - 2 * m) + abs(ne + se - 2 * e);
    // lies: the edge lies along x, so its other side is above or below
    bool lies = down >= across;
    float a = lies ? n : w, b = lies ? s : e;
    float ga = abs(a - m), gb = abs(b - m);
    float2 side = lies ? float2(0, px.y) : float2(px.x, 0);
    if (ga >= gb) side = -side;
    float middle = 0.5 * (m + (ga >= gb ? a : b)), steep = 0.25 * max(ga, gb);
    float2 along = lies ? float2(px.x, 0) : float2(0, px.y);
    float2 on = uv + side * 0.5, p = on - along, q = on + along;
    float dp = At(p) - middle, dq = At(q) - middle;
    bool pend = abs(dp) >= steep, qend = abs(dq) >= steep;
    [loop] for (int k = 1; k < kSteps && !(pend && qend); k++) {
        if (!pend) { p -= along * kStride[k]; dp = At(p) - middle; pend = abs(dp) >= steep; }
        if (!qend) { q += along * kStride[k]; dq = At(q) - middle; qend = abs(dq) >= steep; }
    }
    float lp = lies ? uv.x - p.x : uv.y - p.y, lq = lies ? q.x - uv.x : q.y - uv.y;
    bool nearest_p = lp < lq;
    float shift = 0;
    // the end nearest changes away from this pixel's side: the edge's slope covers part of it
    if (((nearest_p ? dp : dq) < 0) != (m - middle < 0)) shift = 0.5 - min(lp, lq) / (lp + lq);
    float mean = (2 * (n + s + w + e) + nw + ne + sw + se) / 12;
    float single = smoothstep(0, 1, saturate(abs(mean - m) / range));
    shift = max(shift, single * single * kSingle);
    return float4(t0.SampleLevel(ls, uv + side * shift, 0).rgb, colour.a);
}
// t1: how far each pixel moved, in pixels
float4 moving(O i) : SV_Target {
    int2 at = int2(i.p.xy);
    float most = length(t1.Load(int3(at, 0)).xy);
    most = max(most, max(length(t1.Load(int3(at.x - 1, at.y, 0)).xy), length(t1.Load(int3(at.x + 1, at.y, 0)).xy)));
    most = max(most, max(length(t1.Load(int3(at.x, at.y - 1, 0)).xy), length(t1.Load(int3(at.x, at.y + 1, 0)).xy)));
    float much = smoothstep(1, 4, most);
    float4 colour = t0.SampleLevel(ps, i.uv, 0);
    return much > 0 ? lerp(colour, psmain(i), much) : colour;
}
)";

// Subpixel morphological antialiasing, SMAA 1x at its ultra preset with edges from colour (gpu/smaa/SMAA.hlsl)
const char* const kSmaaHead = R"(
#define SMAA_CUSTOM_SL
#define SMAA_PRESET_ULTRA
#define SMAA_RT_METRICS size
#define SMAATexture2D(tex) Texture2D tex
#define SMAATexturePass2D(tex) tex
#define SMAASampleLevelZero(tex, coord) tex.SampleLevel(ls, coord, 0)
#define SMAASampleLevelZeroPoint(tex, coord) tex.SampleLevel(ps, coord, 0)
#define SMAASampleLevelZeroOffset(tex, coord, offset) tex.SampleLevel(ls, coord, 0, offset)
#define SMAASample(tex, coord) tex.SampleLevel(ls, coord, 0)
#define SMAASamplePoint(tex, coord) tex.SampleLevel(ps, coord, 0)
#define SMAASampleOffset(tex, coord, offset) tex.SampleLevel(ls, coord, 0, offset)
#define SMAA_FLATTEN [flatten]
#define SMAA_BRANCH [branch]
// the edge pass's early way out, into a target that is not cleared first
#define discard return float2(0, 0)
)";
const char* const kSmaaPasses = R"(
struct V1 { float4 pos : SV_Position; float2 uv : TEXCOORD0; float4 o[3] : TEXCOORD1; };
struct V2 { float4 pos : SV_Position; float2 uv : TEXCOORD0; float2 at : TEXCOORD1; float4 o[3] : TEXCOORD2; };
struct V3 { float4 pos : SV_Position; float2 uv : TEXCOORD0; float4 o : TEXCOORD1; };
V1 edge_vs(uint id : SV_VertexID) {
    V1 o;
    Triangle(id, o.pos, o.uv);
    SMAAEdgeDetectionVS(o.uv, o.o);
    return o;
}
float4 edge_ps(V1 i) : SV_Target { return float4(SMAAColorEdgeDetectionPS(i.uv, i.o, t0), 0, 0); }
V2 weight_vs(uint id : SV_VertexID) {
    V2 o;
    Triangle(id, o.pos, o.uv);
    SMAABlendingWeightCalculationVS(o.uv, o.at, o.o);
    return o;
}
float4 weight_ps(V2 i) : SV_Target { return SMAABlendingWeightCalculationPS(i.uv, i.at, i.o, t0, t1, t2, 0); }
V3 blend_vs(uint id : SV_VertexID) {
    V3 o;
    Triangle(id, o.pos, o.uv);
    SMAANeighborhoodBlendingVS(o.uv, o.o);
    return o;
}
float4 blend_ps(V3 i) : SV_Target {
    return float4(SMAANeighborhoodBlendingPS(i.uv, i.o, t0, t1).rgb, t0.SampleLevel(ps, i.uv, 0).a);
}
)";

struct Source {
    std::string text;
    uint64_t hash;
    explicit Source(std::string s) : text(std::move(s)), hash(Hash(text.data(), text.size())) {}
};

const Source& FxaaSource() {
    static const Source s(std::string(kHead) + kFxaa);
    return s;
}
const Source& SmaaSource() {
    static const Source s(std::string(kHead) + kSmaaHead + kSmaaLibrary + kSmaaPasses);
    return s;
}

PassInfo Pass(const Source& s, const char* vs, const char* ps, const float size[4]) {
    PassInfo p;
    p.hlsl = s.text.c_str();
    p.hash = s.hash;
    p.vs = vs;
    p.ps = ps;
    p.constants = size;
    p.bytes = 4 * sizeof(float);
    return p;
}

}  // namespace

void PostAA::Prepare(ShaderBuilds& builds, const char* model) {
    const app::PostAA kind = app::Get().post_aa;
    if (kind == prepared_) return;
    prepared_ = kind;
    if (kind == app::PostAA::Off) return;
    auto add = [&](const Source& s, const char* entry, const char* stage) {
        builds.Prepare(builds.Register(s.text, entry, (std::string(stage) + model).c_str()));
    };
    if (kind == app::PostAA::Fxaa) {
        add(FxaaSource(), "vs", "vs_");
        add(FxaaSource(), "psmain", "ps_");
        return;
    }
    for (const char* entry : {"edge_vs", "weight_vs", "blend_vs"}) add(SmaaSource(), entry, "vs_");
    for (const char* entry : {"edge_ps", "weight_ps", "blend_ps"}) add(SmaaSource(), entry, "ps_");
}

void PostAA::PrepareMoving(ShaderBuilds& builds, const char* model) {
    builds.Prepare(builds.Register(FxaaSource().text, "vs", (std::string("vs_") + model).c_str()));
    builds.Prepare(builds.Register(FxaaSource().text, "moving", (std::string("ps_") + model).c_str()));
}

void PostAA::Moving(RenderContext& ctx, TargetBase& t, const Picture& motion) {
    const float size[4] = {1.0f / float(t.w), 1.0f / float(t.h), float(t.w), float(t.h)};
    PassInfo p = Pass(FxaaSource(), "vs", "moving", size);
    p.in[0] = ctx.CopyTarget(t);
    p.in[1] = &motion;
    if (!p.in[0] || !ctx.RunPass(p, t)) LOG_FIRST(1, "post_aa: what moves could not be smoothed");
}

void PostAA::Reset() { edges_ = weights_ = area_ = search_ = nullptr; }

bool PostAA::Ensure(RenderContext& ctx, uint32_t w, uint32_t h) {
    if (!area_) {
        area_ = ctx.MakePicture(AREATEX_WIDTH, AREATEX_HEIGHT, DXGI_FORMAT_R8G8_UNORM, areaTexBytes, AREATEX_PITCH);
    }
    if (!search_) {
        search_ = ctx.MakePicture(SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, DXGI_FORMAT_R8_UNORM, searchTexBytes,
                                  SEARCHTEX_PITCH);
    }
    auto sized = [&](Picture*& p, DXGI_FORMAT fmt) {
        if (p && p->w == w && p->h == h) return;
        if (p) ctx.ReleasePicture(p);
        p = ctx.MakePicture(w, h, fmt);
    };
    sized(edges_, DXGI_FORMAT_R8G8_UNORM);
    sized(weights_, DXGI_FORMAT_R8G8B8A8_UNORM);
    return area_ && search_ && edges_ && weights_;
}

bool PostAA::Smaa(RenderContext& ctx, TargetBase& t, const PassInfo& blend) {
    if (!Ensure(ctx, t.w, t.h)) return false;
    const float* size = static_cast<const float*>(blend.constants);
    PassInfo edge = Pass(SmaaSource(), "edge_vs", "edge_ps", size);
    edge.in[0] = blend.in[0];
    PassInfo weight = Pass(SmaaSource(), "weight_vs", "weight_ps", size);
    weight.in[0] = edges_;
    weight.in[1] = area_;
    weight.in[2] = search_;
    PassInfo out = blend;
    out.in[1] = weights_;
    return ctx.RunPass(edge, *edges_) && ctx.RunPass(weight, *weights_) && ctx.RunPass(out, t);
}

void PostAA::Run(RenderContext& ctx, TargetBase& t) {
    const app::PostAA kind = app::Get().post_aa;
    if (kind == app::PostAA::Off || t.depth) return;
    const float size[4] = {1.0f / float(t.w), 1.0f / float(t.h), float(t.w), float(t.h)};
    Picture* scene = ctx.CopyTarget(t);
    if (!scene) return;
    PassInfo p = kind == app::PostAA::Smaa ? Pass(SmaaSource(), "blend_vs", "blend_ps", size)
                                           : Pass(FxaaSource(), "vs", "psmain", size);
    p.in[0] = scene;
    bool ok = kind == app::PostAA::Smaa ? Smaa(ctx, t, p) : ctx.RunPass(p, t);
    if (!ok) LOG_FIRST(1, "post_aa: a pass failed, the picture stays as it was");
}

}  // namespace gpu
