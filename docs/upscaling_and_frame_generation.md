# Upscaling and frame generation

| Setting | Values | Where |
|---|---|---|
| `upscaling` | `off`, `fsr1`, `fsr3_quality` (67% a side), `fsr3_balanced` (59%), `fsr3_performance` (50%), `fsr3_native` (100%) | FSR 1 everywhere, FSR 3 with Direct3D 12 |
| `frame_generation` | off by default | Direct3D 12 |

- **FSR 1** (`sdk/runtime/gpu/upscale.*`) sharpens the finished frame when `render_percent` is below 100.
- **FSR 3** (`temporal.*`) builds each picture from several frames, so it also smooths edges. The 3D picture is drawn at the size of the
  setting, the display and texts at full size; `render_percent`, MSAA, SSAA, FXAA and SMAA are left out. Native is anti-aliasing alone and
  costs speed, the others save it. What a moving object uncovers has no earlier frame to be smoothed by, so what moves gets FXAA first
  (`PostAA::Moving`). Another renderer uses FSR 1 when the setting names FSR 3.
- **Frame generation** shows a made up frame between two drawn ones. The display and texts are taken from the drawn frame, except with
  HDR output, where they move along. The game draws half of the monitor's rate, or half of the frame rate cap. Frames without a
  3D picture (menus, films) are shown as they are. Behind half transparent parts of the display the drawn frame shows through.
- Both come from AMD's `amd_fidelityfx_dx12.dll` (FidelityFX SDK 1.1.4, MIT), which the build downloads beside the Direct3D 12
  renderer. Without the file the settings are not offered.

## How things move
`motion.*` gives both what the console's game doesn't: how far every pixel moved. Each solid draw of the 3D picture runs its vertex shader
once more with the positions streamed out, as for ray tracing, and is matched with the same draw of the last frame
(`motion_match.h`: by its place in memory, or where a mesh is written elsewhere each frame by its shape and the nearest place; tested by `tests/motion_match_test.cpp`). Its triangles are then drawn with where they are and where they were. What only
moves with the camera follows from the depth and the camera's own movement. A cut to another view starts over.

## For another game
All of it is in `sdk/runtime/gpu`. The game supplies:
- `gpu::kSceneDone` once a frame, when the 3D picture is whole and nothing flat has been drawn over it (here
  `src/game/antialiasing.cpp`). Without it nothing changes.
- Vertex programs with their matrix in c32 to c35 and the viewport in c58 and c59 of the console's registers. A game that keeps
  them elsewhere changes `FindProjection` and `FindPlace` in `d3d12.cpp`.
- No render hooks: the settings are off with them.

## Looking into a fault
`XBE_TEMPORAL_DEBUG` is a sum: 1 FSR 3 shows what it goes by (its motion and depth among it), 2 the made up frames show theirs, 4 they get bars at their
sides, 8 only made up frames are shown, 16 only the drawn ones. With any of them the log says once a second how many draws were not found in the last frame.
