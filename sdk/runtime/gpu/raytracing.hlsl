// The ray tracing settings' passes (gpu/raytracing.cpp), compute shaders with ray queries. Built into raytracing_dxil.h
// by tools/scripts/build_rt_shaders.py, since only DXC compiles them. Space: the camera's, z the distance along its view,
// in the title's units
static const float kBounceReach = 160;  // title units; a person is about 70 tall
static const float kBounce = 0.6;
static const float kGlowReach = 5;      // times an effect's size
static const float kGlow = 3;
static const float kGlowLargest = 120;  // larger ones are haze, sky and painted light, which the levels already have baked in
static const float kSunSize = 0.03;     // of the light the shadows fall from, as a part of its distance
cbuffer B : register(b0) {
    float2 view;      // x and y of a view direction at the picture's right and top edge, z 1
    float2 depth_k;   // depth = x + y / z
    uint2 size;       // of the pass's output
    uint2 full;       // of the depth buffer
    float radius;     // of the occlusion, title units
    uint rays;
    float fade_from;  // distances the effect fades out between
    float fade_to;
    uint step;        // blur: texels between taps
    uint ratio;       // depth texels a traced texel spans, a side
    uint debug;
    float shift;      // pixels the draws lie right and down of where the shaders put them
    uint stride;      // of verts
    uint blended;     // first triangle of the blended draws
    uint shadow_rays; // 0 none
    float shadow_dark;
    float3 sun;       // towards the light the title's shadows fall from
    float shadow_reach;
    uint bounce_rays;
    uint glow_rays;
    uint glow_count;  // additive draws
    uint bounces;     // surfaces a bounced ray goes on to: 1, or more with path tracing
    float2 jitter;    // and this frame alone, after shift
};
RaytracingAccelerationStructure scene : register(t0);
ByteAddressBuffer verts : register(t1);    // clip x and y, z; with colours also the vertex colour and the texture's u and v
ByteAddressBuffer indices : register(t2);  // 32 bit
ByteAddressBuffer owners : register(t3);   // the draw each triangle belongs to
ByteAddressBuffer draws : register(t4);    // Material a draw
ByteAddressBuffer lights : register(t5);   // Light an additive draw
Texture2D<float> depth : register(t6);
Texture2D<float4> traced : register(t7);
Texture2D<float4> coloured : register(t8);
Texture2D<float> shadowed : register(t9);
Texture2D textures[] : register(t0, space1);
SamplerState smooth : register(s0);
RWTexture2D<float4> result : register(u0);
RWByteAddressBuffer lights_out : register(u1);

float2 Octa(float3 n) {
    n /= abs(n.x) + abs(n.y) + abs(n.z);
    float2 o = n.z >= 0 ? n.xy : (1 - abs(n.yx)) * select(n.xy >= 0, 1.0, -1.0);
    return o * 0.5 + 0.5;
}
float3 Unocta(float2 e) {
    e = e * 2 - 1;
    float3 n = float3(e, 1 - abs(e.x) - abs(e.y));
    float t = saturate(-n.z);
    n.xy += select(n.xy >= 0, -t, t);
    return normalize(n);
}
float Distance(uint2 at) { return depth_k.y / max(depth[min(at, full - 1)] - depth_k.x, 1e-9); }
float3 Direction(uint2 at) {
    float2 uv = (float2(at) + 0.5 - shift - jitter) / float2(full);
    return float3((uv * float2(2, -2) + float2(-1, 1)) * view, 1);
}
float3 Corner(uint i) {
    float3 v = asfloat(verts.Load3(indices.Load(i * 4) * stride));
    return float3(v.xy * view, v.z);
}
float3 Normal(uint triangle_index) {
    float3 a = Corner(triangle_index * 3), b = Corner(triangle_index * 3 + 1), c = Corner(triangle_index * 3 + 2);
    return normalize(cross(b - a, c - a));
}
// an instance's id is its first triangle
uint Triangle(uint instance, uint primitive) { return instance + primitive; }
// instances by mask. The fourth holds the triangles of blended draws that hardly show (sort): they have a normal where a
// pixel shows them but stop no light
static const uint kLevel = 1, kMoving = 2, kSolid = kLevel | kMoving, kAll = 0xFF;
// the traced texel's place in the depth buffer
uint2 Place(uint2 at) { return at * ratio + ratio / 2; }

// red: light let through, green: 1 where the surface is one of the traced ones, blue and alpha its normal
[numthreads(8, 8, 1)]
void trace(uint2 at : SV_DispatchThreadID) {
    if (any(at >= size)) return;
    uint2 place = Place(at);
    float z = Distance(place);
    float3 d = Direction(place);
    result[at] = float4(1, 0, 0.5, 0.5);
    if (z >= fade_to && debug != 1) return;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    // the surface the depth buffer holds, for its normal; one drawn but not traced is not found and stays as it is
    RayDesc eye;
    eye.Origin = 0;
    eye.Direction = d;
    eye.TMin = debug == 1 ? 0 : z * 0.997;
    eye.TMax = debug == 1 ? 1e9 : z * 1.003;
    q.TraceRayInline(scene, RAY_FLAG_NONE, kAll, eye);
    q.Proceed();
    if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT) return;
    float3 n = Normal(Triangle(q.CommittedInstanceID(), q.CommittedPrimitiveIndex()));
    if (dot(n, d) > 0) n = -n;
    if (debug == 1) {
        result[at] = float4(n * 0.5 + 0.5, 1);
        return;
    }
    if (!rays) {
        result[at] = float4(1, 1, Octa(n));
        return;
    }
    float3 p = d * q.CommittedRayT() + n * (z * 0.0008 + radius * 0.004);
    float3 t = normalize(abs(n.y) < 0.9 ? cross(n, float3(0, 1, 0)) : cross(n, float3(1, 0, 0)));
    float3 s = cross(n, t);
    // each pixel of a 4 x 4 tile takes its share of one set of directions: the same in every frame, so nothing
    // flickers, and the blur's 4 x 4 taps take the pattern out
    static const uint kTile[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    uint first = kTile[(at.y & 3) * 4 + (at.x & 3)];
    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> near;
    float hidden = 0;
    for (uint i = 0; i < rays; i++) {
        uint k = i * 16 + first;
        float u = (k + 0.5) / (rays * 16), v = reversebits(k) * 2.3283064365386963e-10;
        float r = sqrt(v), phi = 6.2831853 * u * 7;  // the turns spread a pixel's own rays around it
        RayDesc ray;
        ray.Origin = p;
        ray.Direction = t * (r * cos(phi)) + s * (r * sin(phi)) + n * sqrt(1 - v);
        ray.TMin = radius * 0.03;  // past the other side of cables and of cloth
        // shorter for most rays, so that any hit will do: what lies t away counts 1 - (t / radius) squared
        ray.TMax = max(radius * sqrt(frac((k + 0.5) * 0.61803399)), ray.TMin);
        near.TraceRayInline(scene, RAY_FLAG_NONE, kSolid, ray);
        near.Proceed();
        hidden += near.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    }
    float open = max(1 - hidden / rays, 0.2);
    open = lerp(open, 1, saturate((z - fade_from) / (fade_to - fade_from)));
    result[at] = float4(open, 1, Octa(n));
}

// one pass over the traced texels around at, those off its surface left out
float4 Blur(int2 mid, int first, int last, float3 n, float3 p, float slack, float4 none) {
    float sum = 0, weight = 0;
    int2 most = int2((full + ratio - 1) / ratio) - 1;
    for (int y = first; y <= last; y++) {
        for (int x = first; x <= last; x++) {
            int2 o = clamp(mid + int2(x, y) * int(step), 0, most);
            float4 s = traced[o];
            if (s.g < 0.5) continue;
            uint2 place = Place(o);
            float3 there = Direction(place) * Distance(place);
            float off = abs(dot(there - p, n)) / slack;
            float same = saturate(dot(Unocta(s.ba), n) * 2 - 0.6);
            float w = saturate(1 - off) * same;
            sum += s.r * w;
            weight += w;
        }
    }
    return weight > 1e-3 ? float4(sum / weight, 1, none.ba) : none;
}

[numthreads(8, 8, 1)]
void blur(uint2 at : SV_DispatchThreadID) {
    if (any(at >= size)) return;
    float4 own = traced[at];
    if (own.g < 0.5) {
        result[at] = own;
        return;
    }
    uint2 place = Place(at);
    float z = Distance(place);
    result[at] = Blur(at, -2, 1, Unocta(own.ba), Direction(place) * z, z * 0.004 + radius * 0.06, own);
}

// at the depth buffer's size
[numthreads(8, 8, 1)]
void finish(uint2 at : SV_DispatchThreadID) {
    if (any(at >= size)) return;
    float z = Distance(at);
    float3 p = Direction(at) * z;
    int2 mid = at / ratio;
    float4 own = traced[mid];
    if (debug == 1) {
        result[at] = own;
        return;
    }
    if (z >= fade_to) {
        result[at] = 1;
        return;
    }
    // where the texel beneath lies on another surface: the nearest in depth around it says which way this one faces
    float best = own.g > 0.5 ? abs(Distance(Place(mid)) - z) : 1e9;
    if (best > z * 0.004) {
        [unroll] for (int i = 0; i < 8; i++) {
            static const int2 kAround[8] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {1, 1}, {1, -1}, {-1, 1}};
            int2 o = max(mid + kAround[i], 0);
            float4 s = traced[o];
            float away = abs(Distance(Place(o)) - z);
            if (s.g > 0.5 && away < best) {
                best = away;
                own = s;
            }
        }
    }
    if (own.g < 0.5 || best > z * 0.02) {
        result[at] = 1;
        return;
    }
    float4 r = Blur(mid, -1, 1, Unocta(own.ba), p, z * 0.004 + radius * 0.06, float4(own.r, 1, 0, 0));
    result[at] = r.rrrr;
}

// ---- shadows, bounced light and the light of effects: settings of their own, each beside the occlusion above ----
// Colours are the title's own arithmetic: texture times vertex colour, in which a level's light lies baked. Light is
// added up as such, squared from the picture's values.

struct Material {
    uint texture;  // in textures, kNone without
    uint flags;
    uint first;    // of an additive draw: its vertices
    uint count;
    float3 factor;
    float alpha;   // the same for how solid it is
};
struct Light {
    float3 place;
    float size;  // half the draw's extent
    float3 colour;
    float pad;
};
static const uint kNone = 0xFFFFFFFF;
static const uint kVertexColour = 1, kClamp = 2, kBlend = 4, kVertexAlpha = 8, kTextureAlpha = 16, kCull = 32,
                  kCounter = 64;  // counter clockwise is its front

float4 VertexColour(uint v) { return asfloat(verts.Load4(v * stride + 12)); }
float2 Texcoord(uint v) { return asfloat(verts.Load2(v * stride + 28)); }

// what a ray gets back from a triangle; lit: the light the title gives it there
float3 Surface(uint tri, float2 b, out float3 lit) {
    uint3 v = indices.Load3(tri * 12);
    float3 w = float3(1 - b.x - b.y, b);
    float4 own = VertexColour(v.x) * w.x + VertexColour(v.y) * w.y + VertexColour(v.z) * w.z;
    lit = own.rgb;
    float solid = own.a;
    Material m = draws.Load<Material>(owners.Load(tri * 4) * sizeof(Material));
    float3 c = m.factor;
    if (m.flags & kVertexColour) c *= lit;
    else lit = 1;
    if (m.texture != kNone) {
        float2 uv = Texcoord(v.x) * w.x + Texcoord(v.y) * w.y + Texcoord(v.z) * w.z;
        if (m.flags & kClamp) uv = saturate(uv);
        float4 t = textures[NonUniformResourceIndex(m.texture)].SampleLevel(smooth, uv, 3);
        c *= t.rgb;
        solid *= t.a;
    }
    return saturate(c) * (m.flags & kBlend ? saturate(solid) : 1);
}

static const uint kTile8[64] = {0,  32, 8,  40, 2,  34, 10, 42, 48, 16, 56, 24, 50, 18, 58, 26, 12, 44, 4,  36, 14, 46,
                                6,  38, 60, 28, 52, 20, 62, 30, 54, 22, 3,  35, 11, 43, 1,  33, 9,  41, 51, 19, 59, 27,
                                49, 17, 57, 25, 15, 47, 7,  39, 13, 45, 5,  37, 63, 31, 55, 23, 61, 29, 53, 21};

// The title draws most of its levels blended, and lays layers over them that hardly show or not at all just then. The
// blended draws' triangles go to one of two lists, the solid ones and the others, a triangle without size in their place
// in the other list
[numthreads(64, 1, 1)]
void sort(uint id : SV_DispatchThreadID) {
    if (id >= size.x) return;
    uint tri = blended + id;
    uint3 v = indices.Load3(tri * 12);
    Material m = draws.Load<Material>(owners.Load(tri * 4) * sizeof(Material));
    static const float3 kAt[7] = {{0.34, 0.33, 0.33}, {0.8, 0.1, 0.1}, {0.1, 0.8, 0.1}, {0.1, 0.1, 0.8},
                                  {0.45, 0.45, 0.1}, {0.45, 0.1, 0.45}, {0.1, 0.45, 0.45}};
    float solid = 0;
    for (uint i = 0; i < 7; i++) {
        float3 w = kAt[i];
        float a = m.alpha;
        if (m.flags & kVertexAlpha) a *= dot(w, float3(VertexColour(v.x).a, VertexColour(v.y).a, VertexColour(v.z).a));
        if ((m.flags & kTextureAlpha) && m.texture != kNone) {
            float2 uv = Texcoord(v.x) * w.x + Texcoord(v.y) * w.y + Texcoord(v.z) * w.z;
            if (m.flags & kClamp) uv = saturate(uv);
            a *= textures[NonUniformResourceIndex(m.texture)].SampleLevel(smooth, uv, 3).a;
        }
        solid += saturate(a) / 7;
    }
    bool through = solid < 0.5;
    if (debug == 5 && (m.flags & kCull)) {
        float side = dot(Normal(tri), Corner(tri * 3));
        through = through || ((m.flags & kCounter) ? side < 0 : side > 0);
    }
    lights_out.Store3(id * 12, through ? 0 : v);
    lights_out.Store3((size.x + id) * 12, through ? v : 0);
}

// what an additive draw sends out: its middle, its size, and its colour averaged over its corners and its texture
[numthreads(1, 1, 1)]
void glows(uint3 id : SV_DispatchThreadID) {
    Light l = (Light)0;
    Material m = draws.Load<Material>(id.x * sizeof(Material));
    uint taps = min(m.count, 32);
    float3 low = 1e9, high = -1e9, sum = 0;
    for (uint i = 0; i < taps; i++) {
        uint v = m.first + i * m.count / taps;
        float3 p = asfloat(verts.Load3(v * stride));
        p.xy *= view;
        low = min(low, p);
        high = max(high, p);
        float4 c = VertexColour(v);
        sum += (m.flags & kVertexColour) ? c.rgb * c.a : 1;
    }
    sum *= m.factor / max(taps, 1);
    if (m.texture != kNone) {
        float3 t = 0;
        for (uint j = 0; j < 64; j++) {
            float4 c = textures[NonUniformResourceIndex(m.texture)].SampleLevel(smooth, (float2(j & 7, j >> 3) + 0.5) / 8, 2);
            t += c.rgb * c.a;
        }
        sum *= t / 64;
    }
    l.place = (low + high) / 2;
    l.size = length(high - low) / 2;
    l.colour = sum * sum * (1 - smoothstep(0.5, 1, l.size / kGlowLargest));
    lights_out.Store<Light>(id.x * sizeof(Light), l);
}

bool Blocked(float3 from, float3 to, float slack) {
    RayDesc ray;
    float3 way = to - from;
    float far = length(way);
    ray.Origin = from;
    ray.Direction = way / far;
    ray.TMin = 0.5;
    ray.TMax = max(far - slack, 0.5);
    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
    q.TraceRayInline(scene, RAY_FLAG_NONE, kSolid, ray);
    q.Proceed();
    return q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
}

// the light of the effects at p on a surface facing n: every effect counts, and rays find out for some of them, picked by
// their share, how much gets through. first, of 64: which part of the dice's range this place takes
float3 Effects(float3 p, float3 n, uint first, uint picks) {
    float3 all = 0;
    uint picked[4] = {0, 0, 0, 0};
    float so_far = 0;
    float dice[4] = {0, 0, 0, 0};
    for (uint g = 0; g < picks; g++) dice[g] = (first + 64 * g + 0.5) / (64 * picks);
    for (uint i = 0; i < glow_count; i++) {
        Light l = lights.Load<Light>(i * sizeof(Light));
        float3 way = l.place - p;
        float far2 = dot(way, way), reach = l.size * kGlowReach;
        float window = saturate(1 - far2 / (reach * reach));
        float3 c = l.colour * (saturate(dot(n, way) / sqrt(far2 + 1) * 0.8 + 0.2) * window * window * l.size * l.size /
                               (far2 + l.size * l.size));
        float share = c.r + c.g + c.b;
        if (share <= 0) continue;
        all += c;
        so_far += share;
        float take = share / so_far;
        for (uint g = 0; g < picks; g++) {
            if (dice[g] < take) {
                picked[g] = i;
                dice[g] /= take;
            } else {
                dice[g] = (dice[g] - take) / (1 - take);
            }
        }
    }
    if (so_far <= 0.002) return 0;
    float through = 0;
    for (uint g = 0; g < picks; g++) {
        Light l = lights.Load<Light>(picked[g] * sizeof(Light));
        through += !Blocked(p, l.place, l.size * 0.5);
    }
    return all * (kGlow * through / picks);
}

// path tracing: follows a ray on from where it hit, up to bounces surfaces in all. baked gets the light the levels hold,
// effects that of the effects, both as they reach the ray's start. k: the ray's number in its tile of pixels
void Follow(float3 p, float3 n, float3 colour, float3 lit, uint k, inout float3 baked, inout float3 effects) {
    float3 through = 1;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    for (uint b = 1; b < bounces; b++) {
        // the surface's own colour, without the light in it
        float3 own = min(colour / max(lit, 0.02), 0.95);
        through *= own * own;
        if (glow_count) effects += through * Effects(p, n, (k * 29 + b * 23) & 63, 1);
        // the same directions in every frame, as everywhere here
        float2 u = frac(0.5 + (k + 1) * (b == 1 ? float2(0.7548776662, 0.5698402910) : float2(0.8191725134, 0.6710436067)));
        float r = sqrt(u.x), phi = 6.2831853 * u.y;
        float3 t = normalize(abs(n.y) < 0.9 ? cross(n, float3(0, 1, 0)) : cross(n, float3(1, 0, 0)));
        RayDesc ray;
        ray.Origin = p;
        ray.Direction = t * (r * cos(phi)) + cross(n, t) * (r * sin(phi)) + n * sqrt(1 - u.x);
        ray.TMin = 1;
        ray.TMax = kBounceReach;
        q.TraceRayInline(scene, RAY_FLAG_NONE, kSolid, ray);
        q.Proceed();
        if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT) return;
        uint tri = Triangle(q.CommittedInstanceID(), q.CommittedPrimitiveIndex());
        colour = Surface(tri, q.CommittedTriangleBarycentrics(), lit);
        float away = q.CommittedRayT() / kBounceReach;
        baked += through * colour * colour * (1 - away * away);
        n = Normal(tri);
        if (dot(n, ray.Direction) > 0) n = -n;
        p = ray.Origin + ray.Direction * q.CommittedRayT() + n * 0.24;
    }
}

// light to add to the surface over what its vertex colour holds
[numthreads(8, 8, 1)]
void gather(uint2 at : SV_DispatchThreadID) {
    if (any(at >= size)) return;
    result[at] = 0;
    uint2 place = Place(at);
    float z = Distance(place);
    if (z >= fade_to) return;
    float3 d = Direction(place);
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    RayDesc eye;
    eye.Origin = 0;
    eye.Direction = d;
    eye.TMin = z * 0.997;
    eye.TMax = z * 1.003;
    q.TraceRayInline(scene, RAY_FLAG_NONE, kAll, eye);
    q.Proceed();
    if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT) return;
    uint tri = Triangle(q.CommittedInstanceID(), q.CommittedPrimitiveIndex());
    float3 n = Normal(tri), own;
    if (dot(n, d) > 0) n = -n;
    Surface(tri, q.CommittedTriangleBarycentrics(), own);
    float3 p = d * q.CommittedRayT() + n * (z * 0.0008 + 0.24);
    float3 t = normalize(abs(n.y) < 0.9 ? cross(n, float3(0, 1, 0)) : cross(n, float3(1, 0, 0)));
    float3 s = cross(n, t);
    uint first = kTile8[(at.y & 7) * 8 + (at.x & 7)];
    float3 sum = 0, far_light = 0;
    for (uint i = 0; i < bounce_rays; i++) {
        uint k = i * 64 + first;
        float u = (k + 0.5) / (bounce_rays * 64), v = reversebits(k) * 2.3283064365386963e-10;
        float r = sqrt(v), phi = 6.2831853 * u * 7;
        RayDesc ray;
        ray.Origin = p;
        ray.Direction = t * (r * cos(phi)) + s * (r * sin(phi)) + n * sqrt(1 - v);
        ray.TMin = 1;
        ray.TMax = kBounceReach;
        q.TraceRayInline(scene, RAY_FLAG_NONE, kSolid, ray);
        q.Proceed();
        if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT) continue;
        uint hit = Triangle(q.CommittedInstanceID(), q.CommittedPrimitiveIndex());
        float3 lit;
        float3 c = Surface(hit, q.CommittedTriangleBarycentrics(), lit);
        float away = q.CommittedRayT() / kBounceReach;
        sum += c * c * (1 - away * away);
        if (bounces > 1) {
            float3 facing = Normal(hit);
            if (dot(facing, ray.Direction) > 0) facing = -facing;
            Follow(p + ray.Direction * q.CommittedRayT() + facing * 0.24, facing, c, lit, k, sum, far_light);
        }
    }
    float3 own2 = max(own * own, 0.02);
    // the baked light has some of it, so no more than as much again
    if (bounce_rays) {
        sum = min(sum * kBounce / bounce_rays, own2);
        far_light *= kBounce / bounce_rays;
    }
    sum += far_light;
    if (glow_count) sum += Effects(p, n, first, glow_rays);
    float fade = saturate((z - fade_from) / (fade_to - fade_from));
    result[at] = float4(min(sum / own2, 8) * (1 - fade), 0);
}

// the gathered light evened out along the surface: at step 1 the sixteen directions sets around a texel, then at step 4
// its neighbours' averages
[numthreads(8, 8, 1)]
void soften(uint2 at : SV_DispatchThreadID) {
    if (any(at >= size)) return;
    float4 own = traced[at];
    result[at] = coloured[at];
    if (own.g < 0.5) return;
    uint2 place = Place(at);
    float z = Distance(place), slack = z * 0.004 + 2;
    float3 n = Unocta(own.ba), p = Direction(place) * z;
    float4 sum = 0;
    float weight = 0;
    int2 most = int2(size) - 1;
    for (int y = -2; y <= 1; y++) {
        for (int x = -2; x <= 1; x++) {
            int2 o = clamp(int2(at) + int2(x, y) * int(step), 0, most);
            float4 s = traced[o];
            if (s.g < 0.5) continue;
            uint2 there = Place(o);
            float off = abs(dot(Direction(there) * Distance(there) - p, n)) / slack;
            float w = saturate(1 - off) * saturate(dot(Unocta(s.ba), n) * 2 - 0.6);
            sum += coloured[o] * w;
            weight += w;
        }
    }
    if (weight > 1e-3) result[at] = sum / weight;
}

// 0 where a ray towards the light meets a moving object: where cast has to look closer
[numthreads(8, 8, 1)]
void mark(uint2 at : SV_DispatchThreadID) {
    if (any(at >= size)) return;
    result[at] = 1;
    uint2 place = Place(at);
    float z = Distance(place);
    if (z >= fade_to) return;
    float3 t = normalize(abs(sun.y) < 0.9 ? cross(sun, float3(0, 1, 0)) : cross(sun, float3(1, 0, 0)));
    float3 s = cross(sun, t);
    // the four directions of a 2 x 2 tile lie around the edge of the light, so that a soft shadow's rim is found too
    static const float2 kRim[4] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
    float2 o = kRim[(at.y & 1) * 2 + (at.x & 1)] * (kSunSize * 0.8);
    RayDesc ray;
    ray.Origin = Direction(place) * z;
    ray.Direction = normalize(sun + t * o.x + s * o.y);
    ray.TMin = z * 0.002 + 0.2;
    ray.TMax = shadow_reach;
    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
    q.TraceRayInline(scene, RAY_FLAG_NONE, kMoving, ray);
    q.Proceed();
    if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT) result[at] = 0;
}

// the moving objects' shadows on the level, at the depth buffer's size. As the title's own, they leave the objects out
[numthreads(8, 8, 1)]
void cast(uint2 at : SV_DispatchThreadID) {
    if (any(at >= size)) return;
    result[at] = 1;
    if (debug != 9) {
        int2 mid = at / ratio, most = int2((full + ratio - 1) / ratio) - 1;
        float least = 1;
        [unroll] for (int j = 0; j < 25; j++) least = min(least, shadowed[clamp(mid + int2(j % 5, j / 5) - 2, 0, most)]);
        if (least == 1) return;
    }
    float z = Distance(at);
    if (z >= fade_to) return;
    float3 d = Direction(at), p = d * z;
    float3 t = normalize(abs(sun.y) < 0.9 ? cross(sun, float3(0, 1, 0)) : cross(sun, float3(1, 0, 0)));
    float3 s = cross(sun, t);
    static const uint kTile[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    uint first = kTile[(at.y & 3) * 4 + (at.x & 3)];
    float dark = 0;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    for (uint i = 0; i < shadow_rays; i++) {
        uint k = i * 16 + first;
        float u = (k + 0.5) / (shadow_rays * 16), v = reversebits(k) * 2.3283064365386963e-10;
        float r = sqrt(v) * kSunSize, phi = 6.2831853 * u * 7;
        RayDesc ray;
        ray.Origin = p;
        ray.Direction = normalize(sun + t * (r * cos(phi)) + s * (r * sin(phi)));
        ray.TMin = z * 0.002 + 0.2;
        ray.TMax = shadow_reach;
        q.TraceRayInline(scene, RAY_FLAG_NONE, kMoving, ray);
        q.Proceed();
        if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT) continue;
        float far = q.CommittedRayT();
        // a floor in between keeps the shadow to itself
        ray.TMin += 2;
        ray.TMax = max(far, ray.TMin);
        q.TraceRayInline(scene, RAY_FLAG_NONE, kLevel, ray);
        q.Proceed();
        if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT) continue;
        dark += 1 - smoothstep(0.5, 1, far / shadow_reach);
    }
    if (dark == 0) return;
    RayDesc eye;
    eye.Origin = 0;
    eye.Direction = d;
    eye.TMin = z * 0.997;
    eye.TMax = z * 1.003;
    q.TraceRayInline(scene, RAY_FLAG_NONE, kMoving, eye);
    q.Proceed();
    if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT) return;
    result[at] = 1 - dark / shadow_rays;
}

// the shadow at a pixel: the 4 x 4 around it, which hold every direction, those on its own surface
float Shadow(int2 at, float z) {
    float sum = 0, weight = 0;
    bool any_dark = false;
    [unroll] for (int i = 0; i < 16; i++) any_dark = any_dark || shadowed[clamp(at + int2(i & 3, i >> 2) - 2, 0, int2(full) - 1)] < 1;
    if (!any_dark) return 1;
    for (int y = -2; y <= 1; y++) {
        for (int x = -2; x <= 1; x++) {
            int2 o = clamp(at + int2(x, y), 0, int2(full) - 1);
            float w = saturate(1 - abs(Distance(o) - z) / (z * 0.03 + 1));
            sum += shadowed[o] * w;
            weight += w;
        }
    }
    return lerp(1 - shadow_dark, 1, weight > 1e-3 ? sum / weight : shadowed[at]);
}

// for a target with 16 bits a channel: what the picture is brightened by, up to 4, and in alpha two values of 8 bits,
// what the occlusion and the shadows let through
float4 Pack(float3 gain, float open, float shadow) {
    return float4(gain / 4, (round(saturate(open) * 255) * 256 + round(saturate(shadow) * 255)) / 65535);
}

// everything at the depth buffer's size, packed
[numthreads(8, 8, 1)]
void compose(uint2 at : SV_DispatchThreadID) {
    if (any(at >= size)) return;
    result[at] = Pack(1, 1, 1);
    float z = Distance(at);
    if (z >= fade_to) return;
    float shadow = shadow_rays ? Shadow(at, z) : 1;
    int2 mid = at / ratio;
    float4 own = traced[mid];
    int2 from = mid;
    float best = own.g > 0.5 ? abs(Distance(Place(mid)) - z) : 1e9;
    if (best > z * 0.004) {
        [unroll] for (int i = 0; i < 8; i++) {
            static const int2 kAround[8] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {1, 1}, {1, -1}, {-1, 1}};
            int2 o = max(mid + kAround[i], 0);
            float4 s = traced[o];
            float away = abs(Distance(Place(o)) - z);
            if (s.g > 0.5 && away < best) {
                best = away;
                own = s;
                from = o;
            }
        }
    }
    if (own.g < 0.5 || best > z * 0.02) {
        result[at] = Pack(1, 1, shadow);
        return;
    }
    float3 n = Unocta(own.ba), p = Direction(at) * z;
    // a surface turned away from the light has none to lose
    if (shadow_rays) shadow = lerp(1, shadow, smoothstep(0, 0.2, dot(n, sun)));
    float slack = z * 0.004 + radius * 0.06;
    float open = 0, weight = 0;
    float3 light = 0;
    int2 most = int2((full + ratio - 1) / ratio) - 1;
    bool lit = bounce_rays || glow_count;
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            int2 o = clamp(mid + int2(x, y) * 2, 0, most);
            float4 s = traced[o];
            if (s.g < 0.5) continue;
            uint2 place = Place(o);
            float off = abs(dot(Direction(place) * Distance(place) - p, n)) / slack;
            float w = saturate(1 - off) * saturate(dot(Unocta(s.ba), n) * 2 - 0.6);
            open += s.r * w;
            if (lit) light += coloured[o].rgb * w;
            weight += w;
        }
    }
    if (weight > 1e-3) {
        open /= weight;
        light /= weight;
    } else {
        open = own.r;
        light = lit ? coloured[from].rgb : 0;
    }
    result[at] = Pack(sqrt(1 + light), open, shadow);
}
