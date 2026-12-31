#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "gpu/motion.h"

#include <cstdlib>
#include <cstring>
#include <iterator>

#include "core/log.h"
#include "gpu/backend_common.h"
#include "gpu/vertex.h"

using Microsoft::WRL::ComPtr;

namespace gpu {

namespace {

constexpr uint32_t kStride = 3 * sizeof(float);  // clip x and y, w
constexpr uint32_t kMostVertices = 400000;       // ten times what a large level draws
constexpr uint32_t kMostIndices = 3000000;
constexpr DXGI_FORMAT kFormats[2] = {DXGI_FORMAT_R16G16_FLOAT, DXGI_FORMAT_R32_FLOAT};
const D3D12_RESOURCE_STATES kRead = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

enum Param : UINT { kConstants, kDepth };

struct Constants {
    float then[3][4];  // from x, y, w and 1 now to x, y and w then
    float size[2];
    float k[2];
    float jitter[2];
    float unused[2];
};
constexpr UINT kDwords = sizeof(Constants) / 4;

const char* const kHlsl = R"(
cbuffer B : register(b0) {
    float4 then[3];
    float2 size;
    float2 k;
    float2 jitter;
    float2 unused;
};
Texture2D<float> t0 : register(t0);
float Ahead(float d) { return k.y / max(d - k.x, 1e-9); }

struct Full { float4 p : SV_Position; };
Full full(uint id : SV_VertexID) {
    Full o;
    o.p = float4(float2((id << 1) & 2, id & 2) * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
struct Out { float2 motion : SV_Target0; float depth : SV_Target1; };
// as if all stood still and only the camera moved
Out camera(Full i) {
    Out o;
    o.depth = t0.Load(int3(i.p.xy, 0));
    float2 at = (i.p.xy - jitter) / size * float2(2, -2) + float2(-1, 1);
    float w = min(Ahead(o.depth), 1e6);
    float4 now = float4(at * w, w, 1);
    float3 was = float3(dot(then[0], now), dot(then[1], now), dot(then[2], now));
    o.motion = was.z > 1e-3 ? (was.xy / was.z - at) * size * float2(0.5, -0.5) : 0;
    return o;
}

struct Moved {
    float4 p : SV_Position;
    float3 now : NOW;
    float3 was : WAS;
};
Moved corner(float3 now : NOW, float3 was : WAS) {
    Moved o;
    o.p = float4(now.xy, now.z * 0.5, now.z);  // the depth test is the pixel shader's
    o.now = now;
    o.was = was;
    return o;
}
float2 moved(Moved i) : SV_Target0 {
    float ahead = Ahead(t0.Load(int3(i.p.xy, 0)));
    // behind something else, or a hole cut out of the texture
    if (abs(ahead - i.now.z) > i.now.z * 0.004 + 0.05 || i.was.z < 1e-3) discard;
    return (i.was.xy / i.was.z - i.now.xy / i.now.z) * size * float2(0.5, -0.5);
}
)";

struct Entry {
    const char *name, *profile;
};
constexpr Entry kEntries[4] = {{"full", "vs_5_0"}, {"camera", "ps_5_0"}, {"corner", "vs_5_0"}, {"moved", "ps_5_0"}};

void Barrier(ID3D12GraphicsCommandList* cl, ID3D12Resource* r, D3D12_RESOURCE_STATES& cur, D3D12_RESOURCE_STATES want) {
    if (cur == want) return;
    D3D12_RESOURCE_BARRIER b{};
    b.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, cur, want};
    cl->ResourceBarrier(1, &b);
    cur = want;
}

}  // namespace

void Motion::Prepare(ShaderBuilds& builds) {
    for (const Entry& e : kEntries) builds.Code(builds.Register(kHlsl, e.name, e.profile));
}

ComPtr<ID3D12Resource> Motion::Buffer(uint64_t bytes) const {
    D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = bytes;
    d.Height = d.DepthOrArraySize = d.MipLevels = 1;
    d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> r;
    dev_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&r));
    return r;
}

ComPtr<ID3D12PipelineState> Motion::MakeStreamPipeline(ID3D12RootSignature* root, const D3D12_INPUT_ELEMENT_DESC* el,
                                                       uint32_t n, D3D12_SHADER_BYTECODE vs) const {
    const D3D12_SO_DECLARATION_ENTRY so[] = {{0, "SV_Position", 0, 0, 2, 0}, {0, "SV_Position", 0, 3, 1, 0}};
    const UINT stride = kStride;
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
    d.pRootSignature = root;
    d.VS = vs;
    d.StreamOutput = {so, 2, &stride, 1, D3D12_SO_NO_RASTERIZED_STREAM};
    d.InputLayout = {el, n};
    d.SampleMask = UINT_MAX;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
    d.SampleDesc.Count = 1;
    ComPtr<ID3D12PipelineState> pso;
    if (FAILED(dev_->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&pso)))) LOGE("motion: no stream pipeline");
    return pso;
}

bool Motion::MakePipelines(ShaderBuilds& builds) {
    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
    D3D12_ROOT_PARAMETER p[2]{};
    p[kConstants].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    p[kConstants].Constants = {0, 0, kDwords};
    p[kDepth].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    p[kDepth].DescriptorTable = {1, &range};
    p[kDepth].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rd{2, p, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
    ComPtr<ID3DBlob> blob, err;
    if (FAILED(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err)) ||
        FAILED(dev_->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&root_)))) {
        return false;
    }
    D3D12_SHADER_BYTECODE code[4];
    for (int i = 0; i < 4; i++) {
        ID3DBlob* b = builds.Code(builds.Register(kHlsl, kEntries[i].name, kEntries[i].profile));
        if (!b) return false;
        code[i] = {b->GetBufferPointer(), b->GetBufferSize()};
    }
    const D3D12_INPUT_ELEMENT_DESC el[2] = {
        {"NOW", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"WAS", 0, DXGI_FORMAT_R32G32B32_FLOAT, 1, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}};
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
    d.pRootSignature = root_.Get();
    d.SampleMask = UINT_MAX;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.RasterizerState.DepthClipEnable = TRUE;
    d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    d.SampleDesc.Count = 1;
    d.NumRenderTargets = 2;
    for (int i = 0; i < 2; i++) {
        d.RTVFormats[i] = kFormats[i];
        d.BlendState.RenderTarget[i].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    }
    d.VS = code[0];
    d.PS = code[1];
    if (FAILED(dev_->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&camera_pso_)))) return false;
    d.VS = code[2];
    d.PS = code[3];
    d.InputLayout = {el, 2};
    d.NumRenderTargets = 1;
    d.RTVFormats[1] = DXGI_FORMAT_UNKNOWN;
    return SUCCEEDED(dev_->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&moved_pso_)));
}

// the pipelines and the pictures for a w x h scene
bool Motion::Make(const Frame& f, ShaderBuilds& builds, uint32_t w, uint32_t h) {
    if (failed_) return false;
    if (!moved_pso_) {
        D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 2};
        failed_ = !MakePipelines(builds) || FAILED(dev_->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&rtv_)));
        if (failed_) {
            LOGE("motion: the pipelines could not be made");
            return false;
        }
    }
    if (image_[1] && w_ == w && h_ == h) return true;
    w_ = w;
    h_ = h;
    const UINT step = dev_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    for (int i = 0; i < 2; i++) {
        if (image_[i]) f.release(std::move(image_[i]));
        image_[i].Reset();
        D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_DEFAULT};
        D3D12_RESOURCE_DESC d{};
        d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        d.Width = w;
        d.Height = h;
        d.DepthOrArraySize = d.MipLevels = 1;
        d.Format = kFormats[i];
        d.SampleDesc.Count = 1;
        d.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        image_state_[i] = D3D12_RESOURCE_STATE_RENDER_TARGET;
        if (FAILED(dev_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, image_state_[i], nullptr,
                                                 IID_PPV_ARGS(&image_[i])))) {
            LOGE("motion: no memory for the %ux%u pictures", w, h);
            image_[1].Reset();
            return false;
        }
        D3D12_CPU_DESCRIPTOR_HANDLE at = rtv_->GetCPUDescriptorHandleForHeapStart();
        at.ptr += size_t(step) * size_t(i);
        dev_->CreateRenderTargetView(image_[i].Get(), nullptr, at);
    }
    return true;
}

void Motion::Restart() {
    pending_.clear();
    draws_.clear();
    ranges_.clear();
    indices_.clear();
    vertex_count_ = 0;
    streamed_ = false;
}

void Motion::Add(const Draw& d) {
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
    if (vertex_count_ + count > kMostVertices || indices_.size() + size_t(n) * 3 > kMostIndices) {
        LOG_FIRST(1, "motion: the scene is too large, some of it moves with the camera alone");
        return;
    }
    const uint32_t from = uint32_t(indices_.size());
    if (a.strip) {
        uint32_t p = index(0) - low, q = index(1) - low;
        for (uint32_t i = 2; i < n; i++) {
            const uint32_t r = index(i) - low;
            if (p != q && q != r && p != r) indices_.insert(indices_.end(), {p, q, r});
            p = q;
            q = r;
        }
    } else {
        for (uint32_t i = 0; i < n / 3 * 3; i++) indices_.push_back(index(i) - low);
    }
    ranges_.push_back({from, uint32_t(indices_.size()) - from});
    motion::Drawn& k = draws_.emplace_back();
    k.key = d.key;
    const uint32_t shape[2] = {n, count};
    k.shape = Hash(shape, sizeof(shape), d.program);
    k.first = vertex_count_;
    k.count = count;
    k.placed = d.place != nullptr;
    if (d.place) k.place = *d.place;
    k.constants.assign(d.constants, d.constants + d.constant_count);
    Pending& e = pending_.emplace_back();
    e.pso = d.pso;
    std::copy_n(d.buffers_constants, 2, e.constants);
    e.buffer_count = a.buffer_count;
    std::copy_n(d.buffers, a.buffer_count, e.buffers);
    e.first = low;
    e.count = count;
    vertex_count_ += count;
}

bool Motion::Stream(const Frame& f) {
    if (pending_.empty()) return true;
    if (!counter_) {
        counter_ = Buffer(sizeof(uint64_t));
        for (auto& v : verts_) v = Buffer(uint64_t(kMostVertices) * kStride);
    }
    if (!counter_ || !verts_[0] || !verts_[1]) {
        LOG_FIRST(1, "motion: no memory for the vertices");
        counter_.Reset();
        Restart();
        return false;
    }
    ID3D12Resource* to = verts_[now_].Get();
    // buffers go back to the common state with each submission
    D3D12_RESOURCE_STATES counter = D3D12_RESOURCE_STATE_COMMON, verts = D3D12_RESOURCE_STATE_COMMON;
    if (!streamed_) {
        RayTracing::Alloc zero = f.upload(sizeof(uint64_t), sizeof(uint64_t));
        std::memset(zero.cpu, 0, sizeof(uint64_t));
        Barrier(f.cl, counter_.Get(), counter, D3D12_RESOURCE_STATE_COPY_DEST);
        f.cl->CopyBufferRegion(counter_.Get(), 0, zero.res, zero.off, sizeof(uint64_t));
    }
    Barrier(f.cl, counter_.Get(), counter, D3D12_RESOURCE_STATE_STREAM_OUT);
    Barrier(f.cl, to, verts, D3D12_RESOURCE_STATE_STREAM_OUT);
    D3D12_STREAM_OUTPUT_BUFFER_VIEW so{to->GetGPUVirtualAddress(), uint64_t(kMostVertices) * kStride,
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
    Barrier(f.cl, to, verts, D3D12_RESOURCE_STATE_COMMON);
    pending_.clear();
    streamed_ = true;
    return true;
}

bool Motion::Run(const Frame& f, const Scene& s, ShaderBuilds& builds, Result& out) {
    if (!Make(f, builds, s.w, s.h) || !Stream(f)) return false;
    const std::vector<uint32_t> match = motion::Match(before_, draws_);
    motion::Place camera;
    const bool known = motion::Camera(before_, draws_, match, camera);
    if (!known) {
        for (int i = 0; i < 3; i++) camera.m[i][i] = 1;
    }
    Constants c{};
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++) c.then[i][j] = float(camera.m[i][j]);
    c.size[0] = float(s.w);
    c.size[1] = float(s.h);
    c.k[0] = s.k0;
    c.k[1] = s.k1;
    std::copy_n(s.jitter, 2, c.jitter);

    ID3D12GraphicsCommandList* cl = f.cl;
    for (int i = 0; i < 2; i++) Barrier(cl, image_[i].Get(), image_state_[i], D3D12_RESOURCE_STATE_RENDER_TARGET);
    const D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtv_->GetCPUDescriptorHandleForHeapStart();
    cl->OMSetRenderTargets(2, &rtv, TRUE, nullptr);
    const uint32_t slot = f.views(1);
    D3D12_SHADER_RESOURCE_VIEW_DESC sv{};
    sv.Format = DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sv.Texture2D.MipLevels = 1;
    dev_->CreateShaderResourceView(s.depth, &sv, f.cpu(slot));
    cl->SetGraphicsRootSignature(root_.Get());
    cl->SetGraphicsRoot32BitConstants(kConstants, kDwords, &c, 0);
    cl->SetGraphicsRootDescriptorTable(kDepth, f.gpu(slot));
    D3D12_VIEWPORT vp{0, 0, float(s.w), float(s.h), 0, 1};
    D3D12_RECT all{0, 0, LONG(s.w), LONG(s.h)};
    cl->RSSetViewports(1, &vp);
    cl->RSSetScissorRects(1, &all);
    cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cl->SetPipelineState(camera_pso_.Get());
    cl->DrawInstanced(3, 1, 0, 0);

    if (streamed_ && !before_.empty() && !indices_.empty()) {
        const size_t bytes = indices_.size() * sizeof(uint32_t);
        RayTracing::Alloc ib = f.upload(bytes, 16);
        std::memcpy(ib.cpu, indices_.data(), bytes);
        D3D12_INDEX_BUFFER_VIEW iv{ib.gpu, UINT(bytes), DXGI_FORMAT_R32_UINT};
        D3D12_RESOURCE_STATES state[2] = {D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COMMON};
        for (int i = 0; i < 2; i++) Barrier(cl, verts_[i].Get(), state[i], D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
        vp.TopLeftX = s.jitter[0];
        vp.TopLeftY = s.jitter[1];
        cl->RSSetViewports(1, &vp);
        cl->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        cl->SetPipelineState(moved_pso_.Get());
        cl->IASetIndexBuffer(&iv);
        for (size_t i = 0; i < draws_.size(); i++) {
            if (match[i] == motion::kNew || !ranges_[i].count) continue;
            const UINT size = draws_[i].count * kStride;
            const D3D12_VERTEX_BUFFER_VIEW vb[2] = {
                {verts_[now_]->GetGPUVirtualAddress() + uint64_t(draws_[i].first) * kStride, size, kStride},
                {verts_[now_ ^ 1]->GetGPUVirtualAddress() + uint64_t(before_[match[i]].first) * kStride, size, kStride}};
            cl->IASetVertexBuffers(0, 2, vb);
            cl->DrawIndexedInstanced(ranges_[i].count, 1, ranges_[i].first, 0, 0);
        }
        for (int i = 0; i < 2; i++) Barrier(cl, verts_[i].Get(), state[i], D3D12_RESOURCE_STATE_COMMON);
    }
    for (int i = 0; i < 2; i++) Barrier(cl, image_[i].Get(), image_state_[i], kRead);
    out = {image_[0].Get(), image_[1].Get(), !known || motion::Cut(draws_, match)};
    ran_ = true;
    static const bool often = std::getenv("XBE_TEMPORAL_DEBUG") != nullptr;
    if (runs_++ < 3 || (often && runs_ % 60 == 0)) {
        size_t fresh = 0, elsewhere = 0, vertices = 0;
        for (size_t i = 0; i < match.size(); i++) {
            const bool found = match[i] != motion::kNew;
            fresh += !found;
            vertices += found ? 0 : draws_[i].count;
            elsewhere += found && before_[match[i]].key != draws_[i].key;
        }
        LOGR("motion: %zu draws with %u vertices, %zu new with %zu, %zu found by shape, %s", draws_.size(), vertex_count_, fresh,
             vertices, elsewhere, out.cut ? "a cut" : "the camera known");
    }
    return true;
}

void Motion::EndFrame() {
    if (ran_ && streamed_) {
        before_.swap(draws_);
        now_ ^= 1;
    } else {
        before_.clear();
    }
    ran_ = false;
    Restart();
}

void Motion::Drop(const std::function<void(ComPtr<ID3D12Resource>)>& release) {
    Restart();
    before_.clear();
    for (auto* r : {std::addressof(verts_[0]), std::addressof(verts_[1]), std::addressof(counter_),
                    std::addressof(image_[0]), std::addressof(image_[1])}) {
        if (*r) release(std::move(*r));
        r->Reset();
    }
}

}  // namespace gpu
