#pragma once
// A renderer is a DLL of its own, renderers\<name>\<exe>_<name>.dll beside the executable: only the installed ones can be
// used. It exports XbeRenderer and takes everything else from the executable, so both must come from the same build.
#include "gpu/backend.h"

namespace gpu {

struct RendererModule {
    const char* build;       // XBE_RENDERER_BUILD, a hash of the headers they share; read before anything else
    Backend* (*create)();    // the caller's to delete
    bool (*supported)();     // this PC has what it needs
    bool (*complete)();      // the other files of its folder are there and load, null when it has none
};
using RendererModuleProc = const RendererModule* (*)();
inline constexpr char kRendererModuleProc[] = "XbeRenderer";

}  // namespace gpu
