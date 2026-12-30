// The one export of a renderer's DLL. Built into each of them, with the names of its functions (cmake/XbeRecomp.cmake)
#include "gpu/renderer_module.h"
#include "gpu/spirv.h"

#include "renderer_build.h"

#ifndef XBE_RENDERER_COMPLETE
#define XBE_RENDERER_COMPLETE NoFiles
namespace gpu {
constexpr bool (*NoFiles)() = nullptr;
}
#endif

extern "C" __declspec(dllexport) const gpu::RendererModule* XbeRenderer() {
    static const gpu::RendererModule module{XBE_RENDERER_BUILD, [] { return gpu::XBE_RENDERER_CREATE().release(); },
                                            gpu::XBE_RENDERER_SUPPORTED, gpu::XBE_RENDERER_COMPLETE};
    return &module;
}
