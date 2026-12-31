// Where a frame's 3D picture ends and what lies flat over it begins, for the settings that smooth the finished picture
#include "game/ultrawide.h"
#include "gpu/backend.h"
#include "kernel/kernel.h"
#include "xdk/d3d8.h"
#include "xdk/hle.h"

// Play and story scenes (state 0x19) draw a frame in 2CEC0: the level, characters, effects and the glow in 2CBF0, 2C840
// and 10F650, then this: films, fades, the display, texts and radio messages. Paused, the picture behind the menu is a
// copy of the last frame, smoothed already.
X86_EXTERN_FUNC(__imp__sub_0002CD50);
X86_FUNC(sub_0002CD50) {
    constexpr uint32_t kFilm = 0x1E4A7C;  // not 0 while a film plays over the level (115850)
    if (!kernel::R32(kFilm)) d3d::Post(gpu::kSceneDone);
    ultrawide::SceneDone();
    __imp__sub_0002CD50(ctx, base);
}
