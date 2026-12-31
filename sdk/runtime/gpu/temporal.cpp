#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "gpu/temporal.h"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#include "app/app.h"
#include "core/log.h"
#include "gpu/backend.h"
#include "gpu/ffx_api/dx12/ffx_api_dx12.h"
#include "gpu/ffx_api/ffx_api.h"
#include "gpu/ffx_api/ffx_framegeneration.h"
#include "gpu/ffx_api/ffx_upscale.h"

using Microsoft::WRL::ComPtr;

namespace gpu {

namespace {

constexpr DXGI_FORMAT kOutFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr uint32_t kReadable = FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ;
constexpr float kMetres = 0.025f;  // a title unit: a person is about 70 tall

// XBE_TEMPORAL_DEBUG, to look into a fault: 1 FSR 3 shows what it goes by, 2 the made up frames do, 4 they have bars at
// their sides, 8 only they are shown, 16 only
// the drawn ones are, with everything else as before. The sum of several does each
uint32_t Debug() {
    static const char* s = std::getenv("XBE_TEMPORAL_DEBUG");
    return s ? uint32_t(std::atoi(s)) : 0;
}

std::filesystem::path Folder() { return app::ExeDir() / "renderers" / "d3d12"; }

bool Exists(const wchar_t* name) {
    std::error_code ec;
    return std::filesystem::exists(Folder() / name, ec);
}

}  // namespace

struct Temporal::Impl {
    ID3D12Device* dev = nullptr;
    HMODULE dll = nullptr;
    PfnFfxCreateContext create = nullptr;
    PfnFfxDestroyContext destroy = nullptr;
    PfnFfxConfigure configure = nullptr;
    PfnFfxDispatch dispatch = nullptr;

    // upscaling
    uint32_t size[4] = {};
    ffxContext upscale = nullptr;
    ComPtr<ID3D12Resource> out;
    D3D12_RESOURCE_STATES out_state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    bool fresh = false;  // made, no frame yet
    uint32_t failures = 0;

    // frame generation
    ffxContext chain_context = nullptr, generate = nullptr;
    IDXGISwapChain4* chain = nullptr;  // the renderer's to keep
    uint32_t made_for[5] = {};
    uint64_t frame = 0;
    bool prepared = false, cut = false;


    bool MakeOut(uint32_t w, uint32_t h) {
        D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_DEFAULT};
        D3D12_RESOURCE_DESC d{};
        d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        d.Width = w;
        d.Height = h;
        d.DepthOrArraySize = d.MipLevels = 1;
        d.Format = kOutFormat;
        d.SampleDesc.Count = 1;
        d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        out_state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        return SUCCEEDED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, out_state, nullptr, IID_PPV_ARGS(&out)));
    }

    bool MakeUpscale(const Picture& p) {
        if (!MakeOut(p.to_w, p.to_h)) return false;
        ffxCreateBackendDX12Desc backend{};
        backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
        backend.device = dev;
        ffxCreateContextDescUpscale d{};
        d.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
        d.header.pNext = &backend.header;
        d.flags = FFX_UPSCALE_ENABLE_DEPTH_INVERTED | FFX_UPSCALE_ENABLE_AUTO_EXPOSURE | FFX_UPSCALE_ENABLE_NON_LINEAR_COLORSPACE;
        d.maxRenderSize = {p.w, p.h};
        d.maxUpscaleSize = {p.to_w, p.to_h};
        const ffxReturnCode_t r = create(&upscale, &d.header, nullptr);
        if (r != FFX_API_RETURN_OK) LOGE("FSR 3: could not be made, %u", r);
        return r == FFX_API_RETURN_OK;
    }

    bool RunFsr(const Picture& p) {
        ffxDispatchDescUpscale d{};
        d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
        d.commandList = p.cl;
        d.color = ffxApiGetResourceDX12(p.color, kReadable);
        d.depth = ffxApiGetResourceDX12(p.depth, kReadable);
        d.motionVectors = ffxApiGetResourceDX12(p.motion, kReadable);
        d.output = ffxApiGetResourceDX12(out.Get(), FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
        d.jitterOffset = {p.jitter[0], p.jitter[1]};
        d.motionVectorScale = {1, 1};
        d.renderSize = {p.w, p.h};
        d.upscaleSize = {p.to_w, p.to_h};
        d.enableSharpening = true;
        d.sharpness = 0.3f;
        d.frameTimeDelta = p.ms;
        d.preExposure = 1;
        d.reset = p.cut || fresh;
        d.cameraNear = p.near_z;
        d.cameraFar = p.far_z;
        d.cameraFovAngleVertical = p.fov;
        d.viewSpaceToMetersFactor = kMetres;
        d.flags = FFX_UPSCALE_FLAG_NON_LINEAR_COLOR_SRGB;
        if (Debug() & 1) d.flags |= FFX_UPSCALE_FLAG_DRAW_DEBUG_VIEW;
        return dispatch(&upscale, &d.header) == FFX_API_RETURN_OK;
    }


    void ReleaseGenerate() {
        if (generate) destroy(&generate, nullptr);
        generate = nullptr;
        prepared = false;
    }

    static ffxReturnCode_t Generate(ffxDispatchDescFrameGeneration* d, void* user) {
        Impl* i = static_cast<Impl*>(user);
        d->reset = d->reset || i->cut;
        return i->dispatch(&i->generate, &d->header);
    }
};

Temporal::Temporal() : impl_(std::make_unique<Impl>()) {}

Temporal::~Temporal() {
    if (!impl_->dev) return;
    ReleaseSwapChain();
    Release();
    if (impl_->dll) FreeLibrary(impl_->dll);
    g_temporal = 0;
}

void Temporal::Init(ID3D12Device* dev) {
    Impl& i = *impl_;
    i.dev = dev;
    uint32_t can = 0;
    D3D12_FEATURE_DATA_SHADER_MODEL m{D3D_SHADER_MODEL_6_2};
    if (Exists(L"amd_fidelityfx_dx12.dll") && SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &m, sizeof(m))) &&
        m.HighestShaderModel >= D3D_SHADER_MODEL_6_2) {
        i.dll = LoadLibraryExW((Folder() / L"amd_fidelityfx_dx12.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        auto get = [&](const char* name) { return i.dll ? reinterpret_cast<void*>(GetProcAddress(i.dll, name)) : nullptr; };
        i.create = reinterpret_cast<PfnFfxCreateContext>(get("ffxCreateContext"));
        i.destroy = reinterpret_cast<PfnFfxDestroyContext>(get("ffxDestroyContext"));
        i.configure = reinterpret_cast<PfnFfxConfigure>(get("ffxConfigure"));
        i.dispatch = reinterpret_cast<PfnFfxDispatch>(get("ffxDispatch"));
        if (i.create && i.destroy && i.configure && i.dispatch) can |= kCanFsr3 | kCanGenerate;
    }
    g_temporal = can;
}

bool Temporal::Upscales() const { return (g_temporal & kCanFsr3) && impl_->failures < 3; }

bool Temporal::Fits(const Picture& p) const {
    const Impl& i = *impl_;
    return !i.out || (i.size[0] == p.w && i.size[1] == p.h && i.size[2] == p.to_w && i.size[3] == p.to_h);
}

void Temporal::Release() {
    Impl& i = *impl_;
    if (i.upscale) i.destroy(&i.upscale, nullptr);
    i.upscale = nullptr;
    i.out.Reset();
}

ID3D12Resource* Temporal::Upscale(const Picture& p, D3D12_RESOURCE_STATES** state) {
    Impl& i = *impl_;
    if (!i.out) {
        i.size[0] = p.w;
        i.size[1] = p.h;
        i.size[2] = p.to_w;
        i.size[3] = p.to_h;
        if (!i.MakeUpscale(p)) {
            i.failures++;
            return nullptr;
        }
        i.fresh = true;
        LOGR("FSR 3: %ux%u shown at %ux%u", p.w, p.h, p.to_w, p.to_h);
    }
    if (!i.upscale) return nullptr;
    if (i.out_state != D3D12_RESOURCE_STATE_UNORDERED_ACCESS) {
        D3D12_RESOURCE_BARRIER b{};
        b.Transition = {i.out.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, i.out_state, D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
        p.cl->ResourceBarrier(1, &b);
        i.out_state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    }
    const bool ok = i.RunFsr(p);
    i.fresh = false;
    if (!ok) {
        i.failures++;
        return nullptr;
    }
    i.failures = 0;
    *state = &i.out_state;
    return i.out.Get();
}

bool Temporal::MakeSwapChain(IDXGIFactory* factory, ID3D12CommandQueue* queue, HWND hwnd, DXGI_SWAP_CHAIN_DESC1 desc,
                             ComPtr<IDXGISwapChain3>& out) {
    Impl& i = *impl_;
    if (!(g_temporal & kCanGenerate)) return false;
    ffxCreateBackendDX12Desc backend{};
    backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
    backend.device = i.dev;
    IDXGISwapChain4* chain = nullptr;
    ffxCreateContextDescFrameGenerationSwapChainForHwndDX12 d{};
    d.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_FOR_HWND_DX12;
    d.header.pNext = &backend.header;
    d.swapchain = &chain;
    d.hwnd = hwnd;
    d.desc = &desc;
    d.dxgiFactory = factory;
    d.gameQueue = queue;
    const ffxReturnCode_t r = i.create(&i.chain_context, &d.header, nullptr);
    if (r != FFX_API_RETURN_OK || !chain) {
        LOGE("frame generation: no swap chain, %u", r);
        i.chain_context = nullptr;
        g_temporal &= ~kCanGenerate;
        return false;
    }
    i.chain = chain;
    out.Attach(chain);
    LOGR("Frame generation: on");
    return true;
}

bool Temporal::Generates() const { return impl_->chain_context != nullptr; }

void Temporal::ReleaseSwapChain() {
    Impl& i = *impl_;
    if (!i.chain_context) return;
    i.ReleaseGenerate();
    i.destroy(&i.chain_context, nullptr);
    i.chain_context = nullptr;
    i.chain = nullptr;
}

void Temporal::Prepare(const Picture& p, uint32_t shown_w, uint32_t shown_h, DXGI_FORMAT fmt) {
    Impl& i = *impl_;
    if (!i.chain_context) return;
    const uint32_t want[5] = {p.w, p.h, shown_w, shown_h, uint32_t(fmt)};
    if (!i.generate || std::memcmp(want, i.made_for, sizeof(want))) {
        if (i.generate) {
            // off for the frames that still use it
            ffxConfigureDescFrameGeneration off{};
            off.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
            off.swapChain = i.chain;
            off.frameID = i.frame;
            i.configure(&i.generate, &off.header);
            ffxDispatchDescFrameGenerationSwapChainWaitForPresentsDX12 wait{};
            wait.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_WAIT_FOR_PRESENTS_DX12;
            i.dispatch(&i.chain_context, &wait.header);
        }
        i.ReleaseGenerate();
        std::memcpy(i.made_for, want, sizeof(want));
        ffxCreateBackendDX12Desc backend{};
        backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
        backend.device = i.dev;
        ffxCreateContextDescFrameGeneration d{};
        d.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION;
        d.header.pNext = &backend.header;
        d.flags = FFX_FRAMEGENERATION_ENABLE_DEPTH_INVERTED;
        if (fmt == DXGI_FORMAT_R10G10B10A2_UNORM) d.flags |= FFX_FRAMEGENERATION_ENABLE_HIGH_DYNAMIC_RANGE;
        d.displaySize = {shown_w, shown_h};
        d.maxRenderSize = {p.w, p.h};
        d.backBufferFormat = ffxApiGetSurfaceFormatDX12(fmt);
        const ffxReturnCode_t r = i.create(&i.generate, &d.header, nullptr);
        if (r != FFX_API_RETURN_OK) {
            LOG_FIRST(3, "frame generation: could not be made, %u", r);
            i.generate = nullptr;
            return;
        }
    }
    ffxDispatchDescFrameGenerationPrepare d{};
    d.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE;
    d.frameID = i.frame;
    d.commandList = p.cl;
    d.renderSize = {p.w, p.h};
    d.jitterOffset = {p.jitter[0], p.jitter[1]};
    d.motionVectorScale = {1, 1};
    d.frameTimeDelta = p.ms;
    d.cameraNear = p.near_z;
    d.cameraFar = p.far_z;
    d.cameraFovAngleVertical = p.fov;
    d.viewSpaceToMetersFactor = kMetres;
    d.depth = ffxApiGetResourceDX12(p.depth, kReadable);
    d.motionVectors = ffxApiGetResourceDX12(p.motion, kReadable);
    i.prepared = i.dispatch(&i.generate, &d.header) == FFX_API_RETURN_OK;
    if (!i.prepared) LOG_FIRST(3, "frame generation: a frame could not be prepared");
    i.cut = p.cut;
}

void Temporal::Shows(const Shown& s) {
    Impl& i = *impl_;
    if (!i.generate) return;
    ffxConfigureDescFrameGeneration d{};
    d.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
    d.swapChain = i.chain;
    d.frameGenerationCallback = Impl::Generate;
    d.frameGenerationCallbackUserContext = &i;
    d.frameGenerationEnabled = s.on && i.prepared && !(Debug() & 16);
    d.onlyPresentGenerated = Debug() & 8;
    if (Debug() & 2) d.flags |= FFX_FRAMEGENERATION_FLAG_DRAW_DEBUG_VIEW;
    if (Debug() & 4) d.flags |= FFX_FRAMEGENERATION_FLAG_DRAW_DEBUG_TEAR_LINES;
    d.HUDLessColor = ffxApiGetResourceDX12(s.plain, kReadable);
    d.generationRect = {s.x, s.y, s.w, s.h};
    d.frameID = i.frame++;
    if (i.configure(&i.generate, &d.header) != FFX_API_RETURN_OK) LOG_FIRST(3, "frame generation: could not be set up");
    i.prepared = false;
}

}  // namespace gpu
