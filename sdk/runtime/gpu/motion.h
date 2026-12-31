#pragma once
// How far every pixel of the 3D picture moved since the last frame, for the upscaling and frame generation that build on
// earlier frames (gpu/temporal.h). Direct3D 12. The solid draws' vertices are streamed out as the ray tracing's are, and
// each triangle is drawn again with where its corners are and were, so whatever a vertex program does to them counts.
// What only moves with the camera and what is new follow from the camera's own movement
#include <d3d12.h>
#include <wrl/client.h>

#include "gpu/motion_match.h"
#include "gpu/raytracing.h"
#include "gpu/shader_builds.h"

namespace gpu {

class Motion {
public:
    using Frame = RayTracing::Frame;
    struct Draw {
        uint64_t key;               // the mesh's, the same in the next frame
        uint64_t program;           // the vertex program's
        const motion::Place* place;  // null when the draw's constants don't say
        const float* constants;     // to tell several draws of one mesh apart
        uint32_t constant_count;
        ID3D12PipelineState* pso;  // MakeStreamPipeline's
        D3D12_GPU_VIRTUAL_ADDRESS buffers_constants[2];
        const D3D12_VERTEX_BUFFER_VIEW* buffers;
        const Assembled* geometry;
    };
    struct Scene {
        ID3D12Resource* depth;  // one sample, readable by pixel shaders
        uint32_t w, h;
        float jitter[2];        // pixels the picture lies right and down of its vertices
        float k0, k1;           // depth buffer value = k0 + k1 / distance
    };
    struct Result {
        ID3D12Resource* motion = nullptr;  // R16G16_FLOAT: pixels from where a place is to where it was
        ID3D12Resource* depth = nullptr;   // R32_FLOAT, the depth buffer's values. Both are readable by any shader
        bool cut = false;                  // another view than the last frame's
    };

    void Init(ID3D12Device* dev) { dev_ = dev; }
    // has the shaders compiled before a frame needs them
    static void Prepare(ShaderBuilds& builds);
    Microsoft::WRL::ComPtr<ID3D12PipelineState> MakeStreamPipeline(ID3D12RootSignature* root,
                                                                   const D3D12_INPUT_ELEMENT_DESC* el, uint32_t n,
                                                                   D3D12_SHADER_BYTECODE vs) const;
    void Add(const Draw& d);
    // the depth buffer starts over: so does the frame's scene
    void Restart();
    // records the draws kept so far, whose memory is about to go; changes the graphics state
    bool Stream(const Frame& f);
    // false when something could not be made; changes the graphics state
    bool Run(const Frame& f, const Scene& s, ShaderBuilds& builds, Result& out);
    // at each present: the next frame compares with this one, or with nothing when it had no scene
    void EndFrame();
    // the settings that need it are off: everything made goes
    void Drop(const std::function<void(Microsoft::WRL::ComPtr<ID3D12Resource>)>& release);

private:
    struct Pending {
        ID3D12PipelineState* pso;
        D3D12_GPU_VIRTUAL_ADDRESS constants[2];
        D3D12_VERTEX_BUFFER_VIEW buffers[16];
        uint32_t buffer_count, first, count;
    };
    struct Indices {
        uint32_t first, count;
    };
    bool Make(const Frame& f, ShaderBuilds& builds, uint32_t w, uint32_t h);
    bool MakePipelines(ShaderBuilds& builds);
    Microsoft::WRL::ComPtr<ID3D12Resource> Buffer(uint64_t bytes) const;

    ID3D12Device* dev_ = nullptr;
    bool failed_ = false;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> root_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> camera_pso_, moved_pso_;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtv_;
    Microsoft::WRL::ComPtr<ID3D12Resource> verts_[2], counter_;  // this frame's and the last one's in turn
    Microsoft::WRL::ComPtr<ID3D12Resource> image_[2];            // Result's
    D3D12_RESOURCE_STATES image_state_[2] = {};
    uint32_t w_ = 0, h_ = 0;
    uint32_t now_ = 0;  // in verts_
    std::vector<Pending> pending_;
    std::vector<motion::Drawn> draws_, before_;
    std::vector<Indices> ranges_;  // by draws_
    std::vector<uint32_t> indices_;
    uint32_t vertex_count_ = 0;
    bool streamed_ = false, ran_ = false;
    uint64_t runs_ = 0;
};

}  // namespace gpu
