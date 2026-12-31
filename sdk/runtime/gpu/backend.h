#pragma once
#include <atomic>
#include <cstdint>
#include <memory>

#include "app/app.h"
#include "core/host_data.h"
#include "gpu/state.h"

namespace kernel {
struct HostPicture;
}

namespace gpu {

// D3DCLEAR flags as the XDK defines them
enum : uint32_t {
    kClearTarget = 0xF0,  // ARGB channels
    kClearZ = 0x01,
    kClearStencil = 0x02,
};

// Command's id for a frame's 3D picture whole in the render target, with nothing flat drawn over it yet: the post_aa
// setting's passes run there. A game sends it with d3d::Post; its hooks' own ids are others
constexpr uint32_t kSceneDone = 0x5CE4ED0E;
// Command's id for a frame a game draws for the whole of a screen wider than 16:9 (GameInfo::frame_aspect); one without
// it is shown 16:9 there, with black at its sides. Its one float is for what is drawn from here on: 0 as it is, else how
// much narrower flat pictures made for 16:9 have to be to keep their shape. Corners at the screen's sides stay there
constexpr uint32_t kWideFrame = 0x5CE4ED0F;

class Backend {
public:
    virtual ~Backend() = default;
    // the title's back buffer size, the output window may differ
    virtual bool Init(uint32_t width, uint32_t height) = 0;
    // rects: count D3DRECTs (4 x int32), null for the whole viewport
    virtual void Clear(const State& s, uint32_t count, const uint8_t* rects, uint32_t flags, uint32_t color, float z,
                       uint32_t stencil) = 0;
    // indices: the title's 16 bit indices, null for non indexed draws, then start is the first vertex
    virtual void Draw(const State& s, uint32_t prim, uint32_t start, uint32_t count, const uint8_t* indices) = 0;
    // src_kx, src_ky: the source's guest pixels per pixel of its image, above 1 where the console's frame buffer is
    // multisampled or drawn scaled down
    virtual void Copy(const Surface& src, const Surface& dst, uint32_t count, uint32_t src_rects_va,
                      uint32_t dst_points_va, float src_kx, float src_ky) = 0;
    virtual void Present(const Surface& front) = 0;
    // kSceneDone, else RenderHooks::Command
    virtual void Command(const State& /*s*/, uint32_t /*id*/, const float* /*p*/, uint32_t /*n*/) {}
    // the CPU is about to touch this resource's memory: write GPU results back first
    virtual void Sync(uint32_t data_va, uint32_t size) = 0;
    // every picture the GPU drew that guest memory does not have yet, for the renderer that takes over
    virtual void SyncAll() {}
    // a target's picture at the size the host drew it, false when there is none
    virtual bool ReadPicture(uint32_t /*data_va*/, kernel::HostPicture& /*out*/) { return false; }
    // a lock that does not wait for the GPU (NOOVERWRITE): a result a frame or two old is what the console gives too
    virtual void SyncLate(uint32_t data_va) = 0;
    // SyncLate in two for the render thread: DeliverLate (any thread) writes the newest finished copy to guest memory,
    // false when there is none recent; RecordLate (in order with the draws) starts a copy for a later lock
    virtual bool DeliverLate(uint32_t) { return false; }
    virtual void RecordLate(uint32_t) {}
    virtual void Flush() = 0;
    virtual void SetGamma(const uint8_t* ramp /*3 x 256*/) = 0;
    // visibility tests: draws count passing pixels while simple[kMCountEnable / 4] is set, ClearReport zeroes the
    // count, GetReport writes it to a 16 byte report once the GPU is past those draws; without them it stays pending
    virtual void ClearReport() {}
    virtual void GetReport(uint32_t /*report*/) {}

    // the XDK's fences and busy checks against the render thread; a backend that draws at once is never behind
    virtual uint32_t Fence() { return ++fence_; }
    virtual bool FencePending(uint32_t) { return false; }
    virtual void WaitFence(uint32_t) {}
    virtual bool Busy(uint32_t /*resource*/) { return false; }
    virtual void WaitResource(uint32_t /*resource*/) {}
    // until the GPU has drawn present number n, counted from 0; any thread
    virtual void WaitGpuFrame(uint64_t /*n*/) {}
    // the GPU was removed, hung or reset: nothing drawn shows again; any thread
    virtual bool Lost() { return false; }

private:
    uint32_t fence_ = 0;
};

// whether the renderer at work can do the ray tracing settings: Direct3D 12 on a card with DXR 1.1
XBE_HOST_INLINE std::atomic<bool> g_can_ray_trace XBE_HOST_INIT({false});
// what of gpu/temporal.h this PC has, set by the renderer; the settings pages leave out the rest
constexpr uint32_t kCanFsr3 = 1, kCanGenerate = 2;
XBE_HOST_INLINE std::atomic<uint32_t> g_temporal XBE_HOST_INIT({0});
// each drawn frame is shown with a made up one before it, so half as many are drawn for the same rate
XBE_HOST_INLINE std::atomic<bool> g_generating XBE_HOST_INIT({false});
// the graphics card's time for a frame while a ray tracing setting is on, else 0, and RayBudget's level
XBE_HOST_INLINE std::atomic<float> g_card_ms XBE_HOST_INIT({0});
XBE_HOST_INLINE std::atomic<int> g_rays_lowered XBE_HOST_INIT({0});

// each in its renderer's own DLL (gpu/renderer_module.h), for the executable to reach through the functions below
std::unique_ptr<Backend> CreateBackend();  // Direct3D 12
std::unique_ptr<Backend> CreateD3D11Backend();
std::unique_ptr<Backend> CreateVulkanBackend();
bool D3D11Supported();
// a feature level 11_0 device on the hardware adapter the Direct3D 12 renderer uses
bool D3D12Supported();
// a Vulkan 1.3 device with what the Vulkan renderer needs
bool VulkanSupported();

// The installed renderers (gpu/renderer_modules.cpp), any thread. The first question about one loads its DLL.
enum class RendererState { Missing, Broken, Ready };  // Broken: its DLL cannot be loaded or is of another version
RendererState InstalledRenderer(app::Renderer r);
bool RendererOffered(app::Renderer r);  // installed, and this PC has what it needs
// the renderer a setting gets: another one when its own is not installed
app::Renderer Renderer(app::Renderer setting);
std::unique_ptr<Backend> CreateRenderer(app::Renderer setting);  // Renderer(setting)'s backend, null when none is installed
// the same backend driven from a thread of its own: calls return once recorded
std::unique_ptr<Backend> CreateThreadedBackend(std::unique_ptr<Backend> inner);
// as above; a present that finds the setting naming another renderer swaps inner for it, and one that fails to
// start or loses the GPU gives way to the first of the others that starts. renderer: inner's
std::unique_ptr<Backend> CreateThreadedBackend(std::unique_ptr<Backend> inner, app::Renderer renderer);

// perf diagnostic: the title's thread recording for the render thread, and waiting on it
inline std::atomic<uint64_t> g_perf_capture_ns{0}, g_perf_wait_ns{0}, g_perf_waits{0};
inline std::atomic<uint64_t> g_perf_wait_kind_ns[6];  // read-back, resource, fence, flush, copy, next frame
inline std::atomic<uint64_t> g_perf_sync_late{0}, g_perf_sync_block{0};  // read-backs the title waited for, by cause

// the game runs on without showing it: its draws are left out, its frames are neither shown nor paced
inline constexpr uint32_t kNoDraws = 1, kNoPicture = 2;
XBE_HOST_INLINE std::atomic<uint32_t> g_unseen XBE_HOST_INIT({0});

// F3: save the next frame, every draw and target; stays set while the title presents nothing
XBE_HOST_INLINE std::atomic<bool> g_capture XBE_HOST_INIT({false});

// what the renderer in use can do with the msaa and msaa_shading settings, set when it starts
XBE_HOST_INLINE std::atomic<uint32_t> g_msaa_most XBE_HOST_INIT({8});
XBE_HOST_INLINE std::atomic<bool> g_msaa_shades XBE_HOST_INIT({true});

}  // namespace gpu
