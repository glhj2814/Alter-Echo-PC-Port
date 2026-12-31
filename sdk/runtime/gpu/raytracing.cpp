#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "gpu/raytracing.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <memory>
#include <utility>

#include "core/log.h"
#include "gpu/raytracing_dxil.h"

using Microsoft::WRL::ComPtr;

namespace gpu {

namespace {

constexpr uint32_t kColourBytes = 36;         // place, vertex colour, texture coordinates
constexpr uint32_t kMostVertices = 1u << 19;  // levels looked at stream 15 to 30 thousand a frame
constexpr uint64_t kVertexBytes = uint64_t(kMostVertices) * kColourBytes;  // 18 MB
constexpr uint32_t kMostIndices = 3u << 19;
constexpr uint32_t kMostTextures = 512;
constexpr uint32_t kMostGlows = 512;
constexpr uint32_t kLightBytes = 32;  // raytracing.hlsl's Light
constexpr uint32_t kNoTexture = ~0u;
constexpr uint32_t kUsual = 1u << 16;  // vertices and triangles the structures are made for at first
constexpr uint64_t kUsualScratch = 8u << 20;

enum Pass { kTrace, kBlur, kFinish, kGlows, kGather, kSoften, kMark, kCast, kCompose, kSort, kPasses };
enum Param { kConstants, kScene, kVerts, kIndices, kOwners, kDraws, kLights, kLightsOut, kPictures, kResult, kTextures,
             kParams };

// raytracing.hlsl's B
struct Constants {
    float view[2];
    float depth_k[2];
    uint32_t size[2];
    uint32_t full[2];
    float radius;
    uint32_t rays;
    float fade_from;
    float fade_to;
    uint32_t step;
    uint32_t ratio;
    uint32_t debug;
    float shift;
    uint32_t stride;
    uint32_t blended;
    uint32_t shadow_rays;
    float shadow_dark;
    float sun[3];
    float shadow_reach;
    uint32_t bounce_rays;
    uint32_t glow_rays;
    uint32_t glow_count;
    uint32_t bounces;
    float jitter[2];
};

uint32_t Debug() {
    static const char* s = std::getenv("XBE_RT_DEBUG");  // 1 the surfaces traced, 2 the light alone, 5 sort drops culled ones
    return s ? uint32_t(std::atoi(s)) : 0;
}
float Radius() {
    static const char* s = std::getenv("XBE_RT_RADIUS");
    return s ? float(std::atof(s)) : 60.0f;
}

constexpr float kShadowReach = 200;  // title units, faded out over the second half

void UavBarrier(ID3D12GraphicsCommandList* cl, ID3D12Resource* r) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    b.UAV.pResource = r;
    cl->ResourceBarrier(1, &b);
}

}  // namespace

bool RayTracing::Init(ID3D12Device* dev) {
    D3D12_FEATURE_DATA_D3D12_OPTIONS5 o{};
    D3D12_FEATURE_DATA_SHADER_MODEL m{D3D_SHADER_MODEL_6_5};
    ComPtr<ID3D12Device5> d;
    if (FAILED(dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &o, sizeof(o))) ||
        o.RaytracingTier < D3D12_RAYTRACING_TIER_1_1 ||
        FAILED(dev->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &m, sizeof(m))) ||
        m.HighestShaderModel < D3D_SHADER_MODEL_6_5 || FAILED(dev->QueryInterface(IID_PPV_ARGS(&d)))) {
        return false;
    }
    dev_ = std::move(d);
    return true;
}

ComPtr<ID3D12Resource> RayTracing::Buffer(uint64_t bytes, D3D12_RESOURCE_FLAGS flags,
                                          D3D12_RESOURCE_STATES state) const {
    D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = bytes;
    d.Height = d.DepthOrArraySize = d.MipLevels = 1;
    d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    d.Flags = flags;
    ComPtr<ID3D12Resource> r;
    dev_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, state, nullptr, IID_PPV_ARGS(&r));
    return r;
}

void RayTracing::Set(const Features& f) {
    if (f.Any() != on_.Any() || !f.shadows != !on_.shadows) Restart();
    on_ = f;
}

// any thread, once
void RayTracing::Prepare() {
    // constants, structure, vertices, indices, triangles' draws, draws, effects' lights, the same written, then pictures
    // read, the result, and the title's textures
    D3D12_ROOT_PARAMETER p[kParams] = {};
    p[kConstants].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    for (uint32_t i = kScene; i <= kLights; i++) {
        p[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        p[i].Descriptor.ShaderRegister = i - kScene;
    }
    p[kLightsOut].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    p[kLightsOut].Descriptor.ShaderRegister = 1;
    const D3D12_DESCRIPTOR_RANGE ranges[3] = {{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 4, 6, 0, 0},
                                              {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 0},
                                              {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, UINT_MAX, 0, 1, 0}};
    for (uint32_t i = 0; i < 3; i++) {
        p[kPictures + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        p[kPictures + i].DescriptorTable = {1, &ranges[i]};
    }
    D3D12_STATIC_SAMPLER_DESC smooth{};
    smooth.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    smooth.AddressU = smooth.AddressV = smooth.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    smooth.MaxLOD = D3D12_FLOAT32_MAX;
    D3D12_ROOT_SIGNATURE_DESC rd{};
    rd.NumParameters = UINT(std::size(p));
    rd.pParameters = p;
    rd.NumStaticSamplers = 1;
    rd.pStaticSamplers = &smooth;
    ComPtr<ID3DBlob> blob, err;
    if (FAILED(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err)) ||
        FAILED(dev_->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&root_)))) {
        LOGE("ray tracing: no root signature");
        failed_ = true;
    }
    const D3D12_SHADER_BYTECODE code[kPasses] = {
        {kRtTraceDxil, sizeof(kRtTraceDxil)},   {kRtBlurDxil, sizeof(kRtBlurDxil)},
        {kRtFinishDxil, sizeof(kRtFinishDxil)}, {kRtGlowsDxil, sizeof(kRtGlowsDxil)},
        {kRtGatherDxil, sizeof(kRtGatherDxil)}, {kRtSoftenDxil, sizeof(kRtSoftenDxil)},
        {kRtMarkDxil, sizeof(kRtMarkDxil)},     {kRtCastDxil, sizeof(kRtCastDxil)},     {kRtComposeDxil, sizeof(kRtComposeDxil)},
        {kRtSortDxil, sizeof(kRtSortDxil)}};
    for (int i = 0; i < kPasses && !failed_; i++) {
        D3D12_COMPUTE_PIPELINE_STATE_DESC d{};
        d.pRootSignature = root_.Get();
        d.CS = code[i];
        failed_ = FAILED(dev_->CreateComputePipelineState(&d, IID_PPV_ARGS(&passes_[i])));
        if (failed_) LOGE("ray tracing: pipeline %d could not be made", i);
    }
    // here already, since the first frame would wait 60 ms for them
    if (!failed_) MakeBuffers();
    prepared_ = true;
}

static_assert(kPasses == 10, "passes_ in raytracing.h holds one of each");

bool RayTracing::Make() {
    if (!Prepared()) return false;
    if (!verts_) MakeBuffers();
    return !failed_;
}

void RayTracing::MakeBuffers() {
    counter_ = Buffer(sizeof(uint64_t), D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COMMON);
    lights_ = Buffer(kMostGlows * kLightBytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info{};
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS in{};
    in.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    in.NumDescs = kStructures;
    dev_->GetRaytracingAccelerationStructurePrebuildInfo(&in, &info);
    tlas_ = Buffer(info.ResultDataMaxSizeInBytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                   D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
    verts_ = Buffer(kVertexBytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COMMON);
    sorted_ = Buffer(uint64_t(kMostIndices) * 2 * sizeof(uint32_t), D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                     D3D12_RESOURCE_STATE_COMMON);
    failed_ = !counter_ || !tlas_ || !lights_ || !verts_ || !sorted_;
    if (failed_) LOGE("ray tracing: no memory for the scene");
}

ComPtr<ID3D12PipelineState> RayTracing::MakeStreamPipeline(ID3D12RootSignature* root,
                                                           const D3D12_INPUT_ELEMENT_DESC* el, uint32_t n,
                                                           D3D12_SHADER_BYTECODE vs) const {
    const D3D12_SO_DECLARATION_ENTRY so[] = {{0, "SV_Position", 0, 0, 2, 0},
                                             {0, "SV_Position", 0, 3, 1, 0},
                                             {0, "COLOR", 0, 0, 4, 0},
                                             {0, "TEXCOORD", 0, 0, 2, 0}};
    const UINT stride = kColourBytes;
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
    d.pRootSignature = root;
    d.VS = vs;
    d.StreamOutput = {so, 4, &stride, 1, D3D12_SO_NO_RASTERIZED_STREAM};
    d.InputLayout = {el, n};
    d.SampleMask = UINT_MAX;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
    d.SampleDesc.Count = 1;
    ComPtr<ID3D12PipelineState> pso;
    if (FAILED(dev_->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&pso)))) LOGE("ray tracing: no stream pipeline");
    return pso;
}

void RayTracing::Restart() {
    pending_.clear();
    for (auto& v : indices_) v.clear();
    for (auto& v : owners_) v.clear();
    records_.clear();
    glows_.clear();
    textures_.clear();
    texture_index_.clear();
    vertex_count_ = 0;
    streamed_ = false;
    projection_ = {};
    std::fill_n(sun_, 3, 0.0f);
    sun_dark_ = 0;
}

void RayTracing::SetSun(const float way[3]) { std::copy_n(way, 3, sun_); }

// in the table of the title's textures, kNoTexture when it is full
uint32_t RayTracing::TextureIndex(const Material& m) {
    if (!m.texture) return kNoTexture;
    auto [it, made] = texture_index_.try_emplace(m.texture, uint32_t(textures_.size()));
    if (!made) return it->second;
    if (textures_.size() == kMostTextures) return it->second = kNoTexture;
    textures_.emplace_back(m.texture, m.view);
    return it->second;
}

void RayTracing::Add(const Draw& d) {
    const Assembled& a = *d.geometry;
    const uint32_t n = a.index_count ? a.index_count : a.draw_count;
    if (n < 3) return;
    auto index = [&](uint32_t i) {
        if (!a.index_count) return i;
        const uint32_t v = a.index16 ? static_cast<const uint16_t*>(a.index_src)[i]
                                     : static_cast<const uint32_t*>(a.index_src)[i];
        return uint32_t(int32_t(v) + a.base_vertex);
    };
    uint32_t low = UINT32_MAX, high = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t v = index(i);
        low = std::min(low, v);
        high = std::max(high, v);
    }
    const uint32_t count = high - low + 1;
    const bool glow = d.kind == Kind::Glow;
    if (glow && glows_.size() == kMostGlows) return;
    const int part = d.kind == Kind::Moving && on_.shadows ? kMovingPart : d.material->blended ? kBlendedPart : kLevelPart;
    if (vertex_count_ + count > kMostVertices || Indices() + size_t(n) * 3 > kMostIndices) {
        LOG_FIRST(1, "ray tracing: the scene is too large, some of it is left out");
        return;
    }
    const uint32_t shift = vertex_count_ - low;
    std::vector<uint32_t>& to = indices_[size_t(part)];
    if (glow) {
    } else if (a.strip) {
        uint32_t p = index(0), q = index(1);
        for (uint32_t i = 2; i < n; i++) {
            const uint32_t r = index(i);
            // every other one of a strip is wound the other way
            if (p != q && q != r && p != r) {
                if (i & 1) to.insert(to.end(), {q + shift, p + shift, r + shift});
                else to.insert(to.end(), {p + shift, q + shift, r + shift});
            }
            p = q;
            q = r;
        }
    } else {
        for (uint32_t i = 0; i < n / 3 * 3; i++) to.push_back(index(i) + shift);
    }
    const Material& m = *d.material;
    const uint32_t flags = uint32_t(m.vertex_colour) | uint32_t(m.clamp) << 1 | uint32_t(m.blended) << 2 | uint32_t(m.vertex_alpha) << 3 |
                           uint32_t(m.texture_alpha) << 4 | uint32_t(m.cull) << 5 | uint32_t(m.counter) << 6;
    Record r{TextureIndex(m), flags, vertex_count_, count, {}, m.alpha};
    std::copy_n(m.factor, 3, r.factor);
    if (!glow) owners_[size_t(part)].resize(to.size() / 3, uint32_t(records_.size()));
    (glow ? glows_ : records_).push_back(r);
    Pending& e = pending_.emplace_back();
    e.pso = d.pso;
    std::copy_n(d.constants, 2, e.constants);
    e.buffer_count = a.buffer_count;
    std::copy_n(d.buffers, a.buffer_count, e.buffers);
    e.first = low;
    e.count = count;
    vertex_count_ += count;
}

void RayTracing::Barrier(ID3D12GraphicsCommandList* cl, ID3D12Resource* r, D3D12_RESOURCE_STATES& cur,
                         D3D12_RESOURCE_STATES want) {
    if (cur == want) return;
    D3D12_RESOURCE_BARRIER b{};
    b.Transition.pResource = r;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = std::exchange(cur, want);
    b.Transition.StateAfter = want;
    cl->ResourceBarrier(1, &b);
}

bool RayTracing::Stream(const Frame& f) {
    if (pending_.empty()) return true;
    if (!Make()) {
        Restart();
        return false;
    }
    D3D12_RESOURCE_STATES counter = D3D12_RESOURCE_STATE_COMMON;  // buffers go back to it with each submission
    D3D12_RESOURCE_STATES verts = D3D12_RESOURCE_STATE_COMMON;
    if (!streamed_) {
        Alloc zero = f.upload(sizeof(uint64_t), sizeof(uint64_t));
        std::memset(zero.cpu, 0, sizeof(uint64_t));
        Barrier(f.cl, counter_.Get(), counter, D3D12_RESOURCE_STATE_COPY_DEST);
        f.cl->CopyBufferRegion(counter_.Get(), 0, zero.res, zero.off, sizeof(uint64_t));
    }
    Barrier(f.cl, counter_.Get(), counter, D3D12_RESOURCE_STATE_STREAM_OUT);
    Barrier(f.cl, verts_.Get(), verts, D3D12_RESOURCE_STATE_STREAM_OUT);
    D3D12_STREAM_OUTPUT_BUFFER_VIEW so{verts_->GetGPUVirtualAddress(), kVertexBytes,
                                       counter_->GetGPUVirtualAddress()};
    f.cl->SetGraphicsRootSignature(f.root);
    f.cl->SOSetTargets(0, 1, &so);
    f.cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
    ID3D12PipelineState* pso = nullptr;
    for (const Pending& e : pending_) {
        if (e.pso != pso) f.cl->SetPipelineState(pso = e.pso);
        f.cl->SetGraphicsRootConstantBufferView(0, e.constants[0]);
        f.cl->SetGraphicsRootConstantBufferView(1, e.constants[1]);
        f.cl->IASetVertexBuffers(0, e.buffer_count, e.buffers);
        f.cl->DrawInstanced(e.count, 1, e.first, 0);
    }
    f.cl->SOSetTargets(0, 1, nullptr);
    Barrier(f.cl, counter_.Get(), counter, D3D12_RESOURCE_STATE_COMMON);
    Barrier(f.cl, verts_.Get(), verts, D3D12_RESOURCE_STATE_COMMON);
    pending_.clear();
    streamed_ = true;
    return true;
}

// the frame's structures: the level's triangles, with shadows the moving objects', and the blended ones that raytracing.hlsl's
// sort put in either list, each in an instance that takes clip coordinates to the camera's space. The card builds the
// bottom ones side by side, each with a part of scratch_ of its own
void RayTracing::Build(ID3D12GraphicsCommandList4* cl, const Frame& f, D3D12_GPU_VIRTUAL_ADDRESS indices) {
    constexpr uint64_t kAlign = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT;
    const size_t level = indices_[kLevelPart].size(), moving = indices_[kMovingPart].size(), blended = indices_[kBlendedPart].size();
    const D3D12_GPU_VIRTUAL_ADDRESS sorted = sorted_->GetGPUVirtualAddress();
    const struct {
        D3D12_GPU_VIRTUAL_ADDRESS from;
        size_t count, first;  // first: in indices, which the shaders read either way
        UINT mask;
    } parts[kStructures] = {{indices, level, 0, 1},
                            {indices + level * sizeof(uint32_t), moving, level, 2},
                            {sorted, blended, level + moving, 1},
                            {sorted + blended * sizeof(uint32_t), blended, level + moving, 4}};
    D3D12_RAYTRACING_INSTANCE_DESC i[kStructures]{};
    D3D12_RAYTRACING_GEOMETRY_DESC g[kStructures]{};
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC b[kStructures]{};
    uint64_t scratch_at[kStructures] = {}, scratch_bytes = 0;
    uint32_t n = 0;
    for (int part = 0; part < kStructures; part++) {
        const auto& p = parts[part];
        if (!p.count) continue;
        D3D12_RAYTRACING_GEOMETRY_TRIANGLES_DESC& t = g[n].Triangles;
        g[n].Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
        g[n].Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
        t.IndexFormat = DXGI_FORMAT_R32_UINT;
        t.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
        t.IndexCount = kUsual * 3;
        t.VertexCount = kUsual;
        t.VertexBuffer.StrideInBytes = kColourBytes;
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& in = b[n].Inputs;
        in.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
        in.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
        in.NumDescs = 1;
        in.pGeometryDescs = &g[n];
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO usual{}, info{};
        if (!blas_[part]) dev_->GetRaytracingAccelerationStructurePrebuildInfo(&in, &usual);
        t.IndexCount = UINT(p.count);
        t.VertexCount = vertex_count_;
        t.IndexBuffer = p.from;
        t.VertexBuffer.StartAddress = verts_->GetGPUVirtualAddress();
        dev_->GetRaytracingAccelerationStructurePrebuildInfo(&in, &info);
        if (info.ResultDataMaxSizeInBytes > blas_bytes_[part]) {
            if (blas_[part]) f.release(std::move(blas_[part]));
            blas_bytes_[part] = std::max(usual.ResultDataMaxSizeInBytes, info.ResultDataMaxSizeInBytes * 3 / 2);
            blas_[part] = Buffer(blas_bytes_[part], D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                 D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
        }
        if (!blas_[part]) {
            failed_ = true;
            return;
        }
        b[n].DestAccelerationStructureData = blas_[part]->GetGPUVirtualAddress();
        scratch_at[n] = scratch_bytes;
        scratch_bytes += (info.ScratchDataSizeInBytes + kAlign - 1) & ~(kAlign - 1);
        i[n].Transform[0][0] = projection_.x;
        i[n].Transform[1][1] = projection_.y;
        i[n].Transform[2][2] = 1;
        i[n].InstanceID = UINT(p.first / 3);
        i[n].InstanceMask = p.mask;
        i[n].AccelerationStructure = b[n].DestAccelerationStructureData;
        n++;
    }
    Alloc a = f.upload(sizeof(i), D3D12_RAYTRACING_INSTANCE_DESCS_BYTE_ALIGNMENT);
    std::memcpy(a.cpu, i, sizeof(i));
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC t{};
    t.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    t.Inputs.NumDescs = n;
    t.Inputs.InstanceDescs = a.gpu;
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO top{};
    dev_->GetRaytracingAccelerationStructurePrebuildInfo(&t.Inputs, &top);
    scratch_bytes = std::max<uint64_t>(scratch_bytes, top.ScratchDataSizeInBytes);
    if (scratch_bytes > scratch_bytes_) {
        if (scratch_) f.release(std::move(scratch_));
        scratch_bytes_ = std::max(scratch_bytes * 3 / 2, kUsualScratch);
        scratch_ = Buffer(scratch_bytes_, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
    }
    if (!scratch_) {
        scratch_bytes_ = 0;
        failed_ = true;
        return;
    }
    D3D12_RESOURCE_STATES scratch = D3D12_RESOURCE_STATE_COMMON;
    Barrier(cl, scratch_.Get(), scratch, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    for (uint32_t k = 0; k < n; k++) {
        b[k].ScratchAccelerationStructureData = scratch_->GetGPUVirtualAddress() + scratch_at[k];
        cl->BuildRaytracingAccelerationStructure(&b[k], 0, nullptr);
    }
    UavBarrier(cl, nullptr);  // all of them and the scratch
    t.DestAccelerationStructureData = tlas_->GetGPUVirtualAddress();
    t.ScratchAccelerationStructureData = scratch_->GetGPUVirtualAddress();
    cl->BuildRaytracingAccelerationStructure(&t, 0, nullptr);
    UavBarrier(cl, tlas_.Get());
    Barrier(cl, scratch_.Get(), scratch, D3D12_RESOURCE_STATE_COMMON);
}

bool RayTracing::MakeImage(const Frame& f, Image& i, uint32_t w, uint32_t h, DXGI_FORMAT fmt) {
    if (i.res && i.w == w && i.h == h && i.fmt == fmt) return true;
    if (i.res) f.release(std::move(i.res));
    D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = w;
    d.Height = h;
    d.DepthOrArraySize = d.MipLevels = 1;
    d.Format = fmt;
    d.SampleDesc.Count = 1;
    d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    i = {.w = w, .h = h, .fmt = fmt};
    return SUCCEEDED(dev_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, i.state, nullptr,
                                                   IID_PPV_ARGS(&i.res)));
}

void RayTracing::Dispatch(ID3D12GraphicsCommandList4* cl, const Frame& f, int pass, const Views& in, Image& out) {
    const uint32_t slot = f.views(5);
    D3D12_SHADER_RESOURCE_VIEW_DESC sv{};
    sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sv.Texture2D.MipLevels = 1;
    sv.Format = DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    dev_->CreateShaderResourceView(in.depth, &sv, f.cpu(slot));
    uint32_t at = slot + 1;
    for (Image* i : {in.traced, in.coloured, in.shadowed}) {
        if (i) Barrier(cl, i->res.Get(), i->state, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        sv.Format = i ? i->fmt : DXGI_FORMAT_R8G8B8A8_UNORM;
        dev_->CreateShaderResourceView(i ? i->res.Get() : nullptr, &sv, f.cpu(at++));
    }
    Barrier(cl, out.res.Get(), out.state, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    D3D12_UNORDERED_ACCESS_VIEW_DESC uv{};
    uv.Format = out.fmt;
    uv.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    dev_->CreateUnorderedAccessView(out.res.Get(), nullptr, &uv, f.cpu(at));
    cl->SetPipelineState(passes_[pass].Get());
    cl->SetComputeRootDescriptorTable(kPictures, f.gpu(slot));
    cl->SetComputeRootDescriptorTable(kResult, f.gpu(at));
    cl->Dispatch((out.w + 7) / 8, (out.h + 7) / 8, 1);
}

ID3D12Resource* RayTracing::Trace(const Frame& f, const Scene& s) {
    if (!Indices() || !HasProjection() || !Stream(f)) return nullptr;
    ComPtr<ID3D12GraphicsCommandList4> cl;
    if (FAILED(f.cl->QueryInterface(IID_PPV_ARGS(&cl)))) return nullptr;
    // from 4K on a ray's place is 3 pixels wide, which there is less than 2 are at 1440p
    const uint32_t ratio = (s.h >= 2000 ? 3 : 2) + (s.fewer > 2);
    const uint32_t w = (s.w + ratio - 1) / ratio, h = (s.h + ratio - 1) / ratio;
    const bool shadows = on_.shadows && HasSun() && sun_dark_ > 0 && !indices_[kMovingPart].empty();
    const uint32_t glows = on_.glow ? uint32_t(glows_.size()) : 0;
    const bool lit = on_.bounce || glows;
    const bool all = on_.Colours();
    constexpr DXGI_FORMAT kRgba8 = DXGI_FORMAT_R8G8B8A8_UNORM, kHalf = DXGI_FORMAT_R16G16B16A16_FLOAT;
    const DXGI_FORMAT out = Debug() == 1 ? kRgba8 : all ? DXGI_FORMAT_R16G16B16A16_UNORM : DXGI_FORMAT_R8_UNORM;
    if (!MakeImage(f, raw_, w, h, kRgba8) || !MakeImage(f, soft_, w, h, kRgba8) || !MakeImage(f, light_, s.w, s.h, out) ||
        (lit && (!MakeImage(f, gathered_, w, h, kHalf) || !MakeImage(f, evened_, w, h, kHalf))) ||
        (shadows && (!MakeImage(f, shadow_, s.w, s.h, DXGI_FORMAT_R8_UNORM) || !MakeImage(f, marked_, w, h, DXGI_FORMAT_R8_UNORM)))) {
        return nullptr;
    }
    // several lists after each other in the frame's memory
    auto upload = [&](std::initializer_list<std::pair<const void*, size_t>> parts) {
        size_t bytes = 0;
        for (auto& [p, n] : parts) bytes += n;
        Alloc a = f.upload(std::max<size_t>(bytes, 16), 16);
        uint8_t* to = a.cpu;
        for (auto& [p, n] : parts) {
            if (n) std::memcpy(to, p, n);
            to += n;
        }
        return a.gpu;
    };
    auto list = [](const auto& v) { return std::pair<const void*, size_t>{v.data(), v.size() * sizeof(v[0])}; };
    const D3D12_GPU_VIRTUAL_ADDRESS ib = upload({list(indices_[0]), list(indices_[1]), list(indices_[2])});
    D3D12_RESOURCE_STATES verts = D3D12_RESOURCE_STATE_COMMON, lights = D3D12_RESOURCE_STATE_COMMON;
    Barrier(cl.Get(), verts_.Get(), verts, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    Constants c{};
    c.view[0] = projection_.x;
    c.view[1] = projection_.y;
    c.depth_k[0] = projection_.k0;
    c.depth_k[1] = projection_.k1;
    c.full[0] = s.w;
    c.full[1] = s.h;
    c.radius = Radius();
    // by setting, High's by how much is to be spared; the directions still cover every tile of pixels
    auto count = [&](uint8_t set, uint32_t low, uint32_t half, uint32_t high) {
        return set == 0 ? 0 : set == 1 || s.fewer > 1 ? low : s.fewer ? half : high;
    };
    c.rays = count(on_.occlusion, 3, 4, 8);
    c.fade_from = c.radius * 25;
    c.fade_to = c.radius * 50;
    c.ratio = ratio;
    c.debug = Debug();
    c.shift = s.shift;
    c.jitter[0] = s.jitter[0];
    c.jitter[1] = s.jitter[1];
    c.stride = kColourBytes;
    c.blended = uint32_t((indices_[kLevelPart].size() + indices_[kMovingPart].size()) / 3);
    if (shadows) {
        c.shadow_rays = count(on_.shadows, 1, 2, 4);
        c.shadow_dark = sun_dark_;
        c.shadow_reach = kShadowReach;
        std::copy_n(sun_, 3, c.sun);
    }
    c.bounce_rays = count(on_.bounce, 2, 3, 6);
    c.bounces = on_.bounce < 3 || s.fewer > 1 ? 1 : s.fewer ? 2 : 3;
    c.glow_rays = std::max(count(on_.glow, 1, 2, 4), 1u);
    c.glow_count = glows;
    auto constants = [&](uint32_t cw, uint32_t ch, uint32_t step) {
        c.size[0] = cw;
        c.size[1] = ch;
        c.step = step;
        Alloc a = f.upload(sizeof(c), 256);
        std::memcpy(a.cpu, &c, sizeof(c));
        cl->SetComputeRootConstantBufferView(kConstants, a.gpu);
    };
    cl->SetComputeRootSignature(root_.Get());
    cl->SetComputeRootShaderResourceView(kVerts, verts_->GetGPUVirtualAddress());
    cl->SetComputeRootShaderResourceView(kIndices, ib);
    const D3D12_GPU_VIRTUAL_ADDRESS draws = upload({list(records_)});
    {
        const uint32_t slot = f.views(uint32_t(textures_.size()) + 1);
        for (uint32_t i = 0; i < textures_.size(); i++) {
            dev_->CreateShaderResourceView(textures_[i].first.Get(), &textures_[i].second, f.cpu(slot + i));
        }
        cl->SetComputeRootDescriptorTable(kTextures, f.gpu(slot));
        cl->SetComputeRootShaderResourceView(kOwners, upload({list(owners_[0]), list(owners_[1]), list(owners_[2])}));
    }
    if (const uint32_t blended = uint32_t(indices_[kBlendedPart].size() / 3)) {
        D3D12_RESOURCE_STATES sorted = D3D12_RESOURCE_STATE_COMMON;
        Barrier(cl.Get(), sorted_.Get(), sorted, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        constants(blended, 1, 1);
        cl->SetComputeRootShaderResourceView(kDraws, draws);
        cl->SetComputeRootUnorderedAccessView(kLightsOut, sorted_->GetGPUVirtualAddress());
        cl->SetPipelineState(passes_[kSort].Get());
        cl->Dispatch((blended + 63) / 64, 1, 1);
        Barrier(cl.Get(), sorted_.Get(), sorted, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        Build(cl.Get(), f, ib);
        Barrier(cl.Get(), sorted_.Get(), sorted, D3D12_RESOURCE_STATE_COMMON);
    } else {
        Build(cl.Get(), f, ib);
    }
    if (failed_) return nullptr;
    constants(w, h, 1);
    cl->SetComputeRootShaderResourceView(kScene, tlas_->GetGPUVirtualAddress());
    if (lit) cl->SetComputeRootShaderResourceView(kLights, lights_->GetGPUVirtualAddress());
    if (glows) {
        Barrier(cl.Get(), lights_.Get(), lights, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        cl->SetComputeRootShaderResourceView(kDraws, upload({list(glows_)}));
        cl->SetComputeRootUnorderedAccessView(kLightsOut, lights_->GetGPUVirtualAddress());
        cl->SetPipelineState(passes_[kGlows].Get());
        cl->Dispatch(glows, 1, 1);
        Barrier(cl.Get(), lights_.Get(), lights, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }
    // the passes that trace need nothing of each other: first, so that the card can overlap them
    Dispatch(cl.Get(), f, kTrace, {.depth = s.depth}, raw_);
    if (lit) {
        cl->SetComputeRootShaderResourceView(kDraws, draws);
        Dispatch(cl.Get(), f, kGather, {.depth = s.depth}, gathered_);
    }
    if (shadows) Dispatch(cl.Get(), f, kMark, {.depth = s.depth}, marked_);
    if (on_.occlusion) Dispatch(cl.Get(), f, kBlur, {.depth = s.depth, .traced = &raw_}, soft_);
    if (lit) {
        Dispatch(cl.Get(), f, kSoften, {.depth = s.depth, .traced = &raw_, .coloured = &gathered_}, evened_);
        constants(w, h, 4);
        Dispatch(cl.Get(), f, kSoften, {.depth = s.depth, .traced = &raw_, .coloured = &evened_}, gathered_);
    }
    constants(s.w, s.h, 2);
    if (shadows) Dispatch(cl.Get(), f, kCast, {.depth = s.depth, .shadowed = &marked_}, shadow_);
    Image* surfaces = Debug() == 1 || !on_.occlusion ? &raw_ : &soft_;
    if (all && Debug() != 1) {
        Dispatch(cl.Get(), f, kCompose,
                 {.depth = s.depth, .traced = surfaces, .coloured = lit ? &gathered_ : nullptr,
                  .shadowed = shadows ? &shadow_ : nullptr},
                 light_);
    } else {
        Dispatch(cl.Get(), f, kFinish, {.depth = s.depth, .traced = surfaces}, light_);
    }
    Barrier(cl.Get(), verts_.Get(), verts, D3D12_RESOURCE_STATE_COMMON);
    Barrier(cl.Get(), lights_.Get(), lights, D3D12_RESOURCE_STATE_COMMON);
    LOGR_FIRST(1, "ray tracing: %zu triangles, %zu of them moving and %zu blended, %u vertices, view %.4f %.4f, depth %.6f %.3f, %ux%u",
              Indices() / 3, indices_[kMovingPart].size() / 3, indices_[kBlendedPart].size() / 3, vertex_count_, projection_.x,
              projection_.y, projection_.k0, projection_.k1, w, h);
    return light_.res.Get();
}

void RayTracing::Drop(const std::function<void(ComPtr<ID3D12Resource>)>& release) {
    Restart();
    if (!prepared_ || !verts_) return;
    auto drop = [&](ComPtr<ID3D12Resource>& r) {
        if (r) release(std::move(r));
        r.Reset();
    };
    for (auto& r : blas_) drop(r);
    for (auto* r : {std::addressof(verts_), std::addressof(counter_), std::addressof(sorted_), std::addressof(tlas_),
                    std::addressof(scratch_), std::addressof(lights_)}) {
        drop(*r);
    }
    for (Image* i : {&raw_, &soft_, &light_, &gathered_, &evened_, &shadow_, &marked_}) drop(i->res);
    std::fill_n(blas_bytes_, kStructures, uint64_t(0));
    scratch_bytes_ = 0;
    pending_.shrink_to_fit();
    for (auto& v : indices_) v.shrink_to_fit();
}

}  // namespace gpu
