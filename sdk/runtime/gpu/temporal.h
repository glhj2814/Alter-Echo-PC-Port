#pragma once
// Upscaling and anti-aliasing from earlier frames, and made up frames between two drawn ones, on Direct3D 12: AMD's FSR 3
// and its frame generation, on every maker's cards, by amd_fidelityfx_dx12.dll beside the renderer's DLL (gpu/ffx_api, MIT).
// Both are fed by gpu/motion.h. Without the DLL the settings are left out
#include <d3d12.h>
#include <dxgi1_5.h>
#include <wrl/client.h>

#include <functional>
#include <memory>

namespace gpu {

class Temporal {
public:
    // the finished 3D picture, all in a state any shader may read
    struct Picture {
        ID3D12GraphicsCommandList* cl;
        ID3D12Resource *color, *depth, *motion;  // Motion::Result's
        uint32_t w, h;          // of these
        uint32_t to_w, to_h;    // of the picture to make
        float jitter[2];
        float ms;               // since the last frame
        float near_z, far_z;
        float fov;              // up and down, radians
        bool cut;
    };
    struct Shown {
        ID3D12Resource* plain;  // the frame as shown without the display and menus, in a state any shader may read; may be null
        int32_t x, y, w, h;     // of the back buffer: the rest is black
        bool hdr10;
        float peak;             // nits, for hdr10
        bool on;                // false for a frame with no 3D picture: shown as it is
    };

    Temporal();
    ~Temporal();
    // finds what this PC has, for g_temporal
    void Init(ID3D12Device* dev);
    bool Upscales() const;
    // false when Upscale has to be made again for these sizes: Release first
    bool Fits(const Picture& p) const;
    void Release();  // the GPU is idle
    // null on failure; else to_w x to_h, in *state. Leaves its own state on the command list
    ID3D12Resource* Upscale(const Picture& p, D3D12_RESOURCE_STATES** state);

    // a swap chain that shows a made up frame before each one presented; false leaves out alone
    bool MakeSwapChain(IDXGIFactory* factory, ID3D12CommandQueue* queue, HWND hwnd, DXGI_SWAP_CHAIN_DESC1 desc,
                       Microsoft::WRL::ComPtr<IDXGISwapChain3>& out);
    bool Generates() const;
    // the swap chain and every buffer of it are let go of and the GPU is idle
    void ReleaseSwapChain();
    // what the next made up frame needs of the 3D picture; once a frame, before Shows
    void Prepare(const Picture& p, uint32_t shown_w, uint32_t shown_h, DXGI_FORMAT fmt);
    // before each present
    void Shows(const Shown& s);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace gpu
