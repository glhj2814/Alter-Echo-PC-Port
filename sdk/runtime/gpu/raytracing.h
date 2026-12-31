#pragma once
// The ray tracing settings: ambient occlusion, shadows, bounced light and the light of effects by ray queries (DXR 1.1)
// over the finished 3D picture, Direct3D 12 only.
// The title's geometry only exists as draws, so each solid draw's vertex shader runs once more over its vertices with
// the results streamed into a buffer; the frame's structure is built from that, and the picture darkened where
// surfaces near each other keep the light out. A ray's hit has the colour the title gives it: texture times vertex
// colour, which holds the light baked into its levels. Nothing is made until a setting is on
#include <algorithm>
#include <d3d12.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

#include "gpu/vertex.h"

namespace gpu {

class RayTracing {
public:
    struct Alloc {
        ID3D12Resource* res;
        uint64_t off;
        uint8_t* cpu;
        D3D12_GPU_VIRTUAL_ADDRESS gpu;
    };
    // the renderer's side of a frame, from the thread it records on
    struct Frame {
        ID3D12GraphicsCommandList* cl;
        ID3D12RootSignature* root;                                // the draws', allowing stream output
        std::function<Alloc(uint64_t size, uint64_t align)> upload;  // memory that lives as long as the frame
        std::function<void(Microsoft::WRL::ComPtr<ID3D12Resource>)> release;  // once the GPU is past it
        std::function<uint32_t(uint32_t n)> views;                // n descriptors in a row
        std::function<D3D12_CPU_DESCRIPTOR_HANDLE(uint32_t)> cpu;
        std::function<D3D12_GPU_DESCRIPTOR_HANDLE(uint32_t)> gpu;
    };
    // what each setting asks for: 0 off, 1 low, 2 high; bounce also 3, path tracing
    struct Features {
        uint8_t occlusion = 0, shadows = 0, bounce = 0, glow = 0;
        bool operator==(const Features&) const = default;
        bool Any() const { return occlusion || shadows || bounce || glow; }
        // more than the occlusion, which alone needs one channel
        bool Colours() const { return shadows || bounce || glow; }
    };
    enum class Kind : uint8_t { Level, Moving, Glow };  // Glow: an additive effect, which stops no ray
    // what gives a surface its colour
    struct Material {
        ID3D12Resource* texture = nullptr;  // readable by compute shaders
        D3D12_SHADER_RESOURCE_VIEW_DESC view{};
        bool vertex_colour = true, clamp = false;
        bool blended = false;  // over what is behind it, as solid as alpha and what it is multiplied with
        bool vertex_alpha = false, texture_alpha = false;
        bool cull = false, counter = false;  // only one side shows, and which
        float factor[3] = {1, 1, 1}, alpha = 1;
    };
    struct Draw {
        Kind kind;
        const Material* material;
        ID3D12PipelineState* pso;  // MakeStreamPipeline's
        D3D12_GPU_VIRTUAL_ADDRESS constants[2];
        const D3D12_VERTEX_BUFFER_VIEW* buffers;
        const Assembled* geometry;
    };
    // how the title projects: from a draw's constants, false when they are no perspective view
    struct Projection {
        float x = 0, y = 0;    // of a view direction at the picture's right and top edge, z 1
        float k0 = 0, k1 = 0;  // depth buffer value = k0 + k1 / distance
    };
    struct Scene {
        ID3D12Resource* depth;  // one sample, readable by compute shaders
        uint32_t w, h;
        float shift;  // pixels the draws lie right and down of their clip coordinates
        float jitter[2] = {};  // and further, right and down, for this frame alone
        int fewer = 0;  // RayBudget's level
    };

    // whether the device traces rays; keeps it for the rest
    bool Init(ID3D12Device* dev);
    bool Ready() const { return dev_ != nullptr; }
    // the settings, and once they ask for something the pipelines and buffers: a fifth of a second on a cold start, so
    // the caller has Prepare run on a build thread. Nothing is kept or traced before Prepared, nor after a failure
    void Set(const Features& f);
    const Features& On() const { return on_; }
    void Prepare();
    bool Prepared() const { return prepared_ && !failed_; }
    // the pipeline that streams a draw's positions, colours and texture coordinates, from the draw's own
    // input layout and vertex shader
    Microsoft::WRL::ComPtr<ID3D12PipelineState> MakeStreamPipeline(ID3D12RootSignature* root,
                                                                   const D3D12_INPUT_ELEMENT_DESC* el, uint32_t n,
                                                                   D3D12_SHADER_BYTECODE vs) const;
    void Add(const Draw& d);
    bool HasProjection() const { return projection_.x != 0; }
    void SetProjection(const Projection& p) { projection_ = p; }
    // towards the light the title's own shadow falls from, in the camera's space, and how much of the picture it takes
    void SetSun(const float way[3]);
    bool HasSun() const { return sun_[0] != 0 || sun_[1] != 0 || sun_[2] != 0; }
    void Darken(float dark) { sun_dark_ = std::max(sun_dark_, dark); }
    // the depth buffer starts over: so does the scene
    void Restart();
    // records the draws kept so far, whose memory is about to go; changes the graphics state
    bool Stream(const Frame& f);
    // the light to put on the picture, in the state LightState has, null when there is nothing to trace: with the
    // occlusion alone R8, what it lets through, else Pack's of raytracing.hlsl; changes the graphics and compute state
    ID3D12Resource* Trace(const Frame& f, const Scene& s);
    D3D12_RESOURCE_STATES* LightState() { return &light_.state; }
    // the setting is off: everything made goes
    void Drop(const std::function<void(Microsoft::WRL::ComPtr<ID3D12Resource>)>& release);

private:
    // the scene's triangles. Moving: with shadows the objects that cast them, which else are part of the level. The blended
    // ones make two structures, those that are solid and those hardly seen
    static constexpr int kLevelPart = 0, kMovingPart = 1, kBlendedPart = 2, kParts = 3, kStructures = 4;

    struct Image {
        Microsoft::WRL::ComPtr<ID3D12Resource> res;
        D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        uint32_t w = 0, h = 0;
        DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN;
    };
    struct Pending {
        ID3D12PipelineState* pso;
        D3D12_GPU_VIRTUAL_ADDRESS constants[2];
        D3D12_VERTEX_BUFFER_VIEW buffers[16];
        uint32_t buffer_count, first, count;
    };
    // raytracing.hlsl's Material
    struct Record {
        uint32_t texture, flags, first, count;
        float factor[3], alpha;
    };
    struct Views {
        ID3D12Resource* depth = nullptr;
        Image *traced = nullptr, *coloured = nullptr, *shadowed = nullptr;
    };
    bool Make();  // the buffers, should Drop have taken them
    void MakeBuffers();
    size_t Indices() const { return indices_[0].size() + indices_[1].size() + indices_[2].size(); }
    bool MakeImage(const Frame& f, Image& i, uint32_t w, uint32_t h, DXGI_FORMAT fmt);
    Microsoft::WRL::ComPtr<ID3D12Resource> Buffer(uint64_t bytes, D3D12_RESOURCE_FLAGS flags,
                                                  D3D12_RESOURCE_STATES state) const;
    uint32_t TextureIndex(const Material& m);
    bool BuildBottom(ID3D12GraphicsCommandList4* cl, const Frame& f, int part, D3D12_GPU_VIRTUAL_ADDRESS indices, size_t count);
    void Build(ID3D12GraphicsCommandList4* cl, const Frame& f, D3D12_GPU_VIRTUAL_ADDRESS indices);
    void Dispatch(ID3D12GraphicsCommandList4* cl, const Frame& f, int pass, const Views& in, Image& out);
    static void Barrier(ID3D12GraphicsCommandList* cl, ID3D12Resource* r, D3D12_RESOURCE_STATES& cur,
                        D3D12_RESOURCE_STATES want);

    Microsoft::WRL::ComPtr<ID3D12Device5> dev_;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> root_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> passes_[10];  // kPasses
    std::atomic<bool> prepared_{false};
    bool failed_ = false;
    Features on_;
    Microsoft::WRL::ComPtr<ID3D12Resource> verts_, counter_, blas_[kStructures], sorted_, tlas_, scratch_, lights_;
    uint64_t blas_bytes_[kStructures] = {}, scratch_bytes_ = 0;
    Image raw_, soft_, light_, gathered_, evened_, shadow_, marked_;
    std::vector<Pending> pending_;
    std::array<std::vector<uint32_t>, kParts> indices_;
    std::array<std::vector<uint32_t>, kParts> owners_;  // a triangle's record
    std::vector<Record> records_;                  // of the solid draws
    std::vector<Record> glows_;                    // of the additive ones
    std::vector<std::pair<Microsoft::WRL::ComPtr<ID3D12Resource>, D3D12_SHADER_RESOURCE_VIEW_DESC>> textures_;
    std::unordered_map<ID3D12Resource*, uint32_t> texture_index_;
    float sun_[3] = {}, sun_dark_ = 0;
    uint32_t vertex_count_ = 0;  // of the scene, the pending draws' included
    bool streamed_ = false;      // some of it is in verts_ already
    Projection projection_;
};

}  // namespace gpu
