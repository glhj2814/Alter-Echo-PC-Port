# High frame rates

Status 25 December 2026, work goes on. The fixes below are in `src/game/frame_rate.cpp`. The behaviour comes from reading the code
and, where it says measured, from runs of the test build named below.

## Goal

At 2560x1440, at most 1 to 2 % late frames in steady play at every offered cap (30, 60, 75, 90, 120, 144, 165, 240, 360 and refresh
rate), with each renderer, in the busiest scene too. Above that, up to
3840x2160, the caps should hold as well; where the graphics card is measured to be the limit, the highest resolution that it holds steadily
at that cap counts instead. The only 4K display at hand runs at 60 Hz, so 4K above 60 fps cannot be checked on a screen.

## What the frame rate cap does

`SwapFrame` (sdk/runtime/xdk/d3d8.cpp) calls the renderer's `Present`, then `app::Pace()` (sdk/runtime/app/main.cpp),
which waits until 1/cap seconds after the last frame. Cap 0 does not wait, cap 1 uses the display's refresh rate.
Neither the port nor the game interpolates between frames.

The game measures the length of each frame (5C8C0, end of frame) and uses it as its next step (43DB0: raw step 1E8F90,
scaled step 1E8F94, game time 1E8F9C). The step is variable; 1/59.94 is only its value at start.
Logic therefore runs once per drawn frame, at any rate.

## Depends on the frame rate (from the code)

| Place | Effect above 60 fps | Fix |
|---|---|---|
| 5C8C0, cutscenes | after one frame over 25 ms, frames under 25 ms wait for a 60 Hz vertical blank. Measured: 77 fps at a cap of 120, 111 fps at 240 | do not wait. Measured: 120 and 239 fps, cuts up to 1.2 % earlier than at 60 |
| D58B0, player in the air | animation changes after 61 frames of falling. Measured with the condition forced: 1.02 s at 60, 0.52 s at 120, 0.29 s at 240, 0.18 s without a cap; 2.03 s at 30 | count 60 times a second. Measured: 1.01 to 1.03 s at 60, 120, 240 and without a cap; a 30 fps frame counts as two: 1.03 s at 30 |
| 1D630, 1EF30, loading screens | background and bar move by the frame, but these screens run at 20 to 40 fps at any cap | none needed |
| 11C930, loading at a cap of 30 | draws the loading screen when two 60 Hz ticks passed since the last drawing began; at 30 fps one drawing takes that long, so loading gets hardly any time. Measured: no title menu within 45 s | loading gets at least the time the last drawing took. Measured: menu at once, level in 0.5 s, 60 fps unchanged |
| 139C70, the Time Dilation grid | the last part of each beat, where the cursor arrives, drops the time it ran over (1.5 frames on average). A beat at 60 / 120 / 240 fps was 0.868 / 0.867 / 0.858 s with full energy, 0.467 / 0.450 / 0.446 s with a third and 0.417 / 0.411 / 0.407 s with none: up to 4.6 % too fast | the cursor rests until the beat is as long as at 59.94 fps. Then at most 1.2 % off from 90 to 360 fps, see below |
| 436B0, 3F7B0, screen shake | new random offset each frame | none |
| E1AD0, script timers | at most one event a frame, so timers of 0.03 s and less repeat faster | perhaps at least 1/60 s |

The beats come from running the original's own code for the grid (13A1A0 and what it calls) in an x86 emulator with frames of a set
length and a player who presses on every beat. Beats without a press were the same at any rate to 2 %. The attacks that follow the grid
change from one to the next at a frame's end, so each can be up to one 60 Hz frame shorter at high rates; their motions are time based.
On top of that the grid and its attacks run at "Time Dilation speed" (PC Settings, Controls), 85 % of the console's unless changed: the
whole game's step is scaled while they are up (5C8C0), and the sounds that are fitted to a beat (6FCD0) with it. Whether the console
itself held 60 there is not known; at 30 its own beats would be 4 to 7 % longer. The log has a line for each grid and its attacks. The original's disc in an Xbox emulator, at 30 to 45 fps, gave 0.867 s
for a beat without a press (56 beats). 100 % is therefore the original speed and 85 % a slowdown on purpose.
A new press of a face button or the D-pad from 0.75 s into the attacks on ends them early, in the original too (135C00). A button still
held from the grid does not. The log line says when a press did it.

While the grid or its attacks run, holding a button never fast-forwards (`src/game/skip.cpp`).

Time based in the code: camera paths, normal timers, effects, controller repeats, slow motion.
Measured with a fixed step in a quiet level (L00_A1): 60, 120 and 240 fps give the same running speed and jump height. Positions differ by at
most about 12 units while running (about 200 units a second) and 1.4 at rest. Fights cannot be compared so: two 60 fps runs drift apart too.
Not analysed: position history (4C590, 4C710), particles, blends without a step.

## D3D11, D3D12 and Vulkan compared

Core i9-12900K, GeForce RTX 3080, driver 610.88, 3840x2160, windowed and off screen, vsync off, no MSAA. Each cell: a quiet level
(L02_A1) / a fight (L03_A5). The first 10 s after the load run at a cap of 60, the others last 8 s after them.

| | D3D11 | D3D12 | Vulkan |
|---|---|---|---|
| Late, first 10 s, cap 60 | 0.33 / 0.51 % | 0.33 / 0.51 % | 0.50 / 0.85 % |
| Late, steady, cap 60 | 0.00 / 0.00 % | 0.00 / 0.00 % | 0.00 / 0.00 % |
| Late, steady, cap 120 | 0.00 / 0.00 % | 0.00 / 0.00 % | 0.00 / 0.00 % |
| Late, steady, cap 240 | 0.06 / 1.20 % | 0.00 / 0.48 % | 0.06 / 0.06 % |
| Late, steady, cap 360 | 7.61 / 30.7 % | 5.08 / 7.56 % | 5.94 / 10.1 % |
| Slowest 1 %, cap 240 | 4.78 / 7.23 ms | 4.37 / 6.11 ms | 4.78 / 4.78 ms |
| Slowest 1 %, cap 360 | 6.85 / 12.5 ms | 6.34 / 6.50 ms | 5.47 / 7.53 ms |
| CPU time per frame, cap 240 | 4.37 / 4.12 ms | 3.78 / 3.61 ms | 3.47 / 3.56 ms |
| Without a cap | 341 / 250 fps | 435 / 314 fps | 338 / 297 fps |
| Video memory, most | 376 / 419 MB | 388 / 429 MB | 518 / 518 MB |

## 2560x1440, every cap

Late frames in steady play in the fight (L03_A5), in percent. Where a cap was run more than once each run's figure is given.

| Cap | D3D11 | D3D12 | Vulkan |
|---|---|---|---|
| 30, 60, 75, 90, 120, 144 | 0 | 0 | 0 |
| 165 | 0.09 | 0 | 0 |
| Refresh rate (239 Hz) | 0.26 | 0.06 | 0.09 |
| 240 | 0.06 / 0.12 | 0 / 0.18 | 0.06 / 0.06 |
| 360 | 1.12 / **2.42** / 0.93 / **2.22** | 0.64 / 0.36 / 1.05 | **2.38** / 0.80 / 1.10 / 1.06 |

In the quiet level (L02_A1) no cap from 30 to 240 is over 0.19 %; 360 gives 0.72, 0.32 and 0.64 %. In the first 10 s after a load, at a cap
of 60, 0.1 to 0.9 % are late, all renderers. At 3840x2160 and a cap of 60: 0 to 0.04 % in steady play.

At 1920x1080 in the fight: 0 % at 60 and 120, 0.06 to 0.12 % at 240, 1.41 / 0.64 / 1.43 % at 360.

All these runs are valid: none was slowed or paused by the queue. Fights do not go the same way twice, so differences of a few tenths of a
percent mean nothing.

## Highest resolution that holds each cap

In the fight, late frames in steady play. A resolution counts as steady at up to 2 %.

| Cap | D3D11 | D3D12 | Vulkan |
|---|---|---|---|
| 30, 60, 75, 90, 120, 144, 165, 240, refresh rate | 3840x2160 | 3840x2160 | 3840x2160 |
| 360, a browser and the desktop at 8 to 12 % of the card | 2880x1620 | 2880x1620, 3200x1800 at times | 2880x1620 |
| 360, nothing else on the card (one run each) | not measured | 3840x2160 (0.29 %) | 3840x2160 (0.54 %) |

At 3840x2160 the caps of 60, 120, 144, 165 and 240 were measured (0 to 0.30 % late; earlier D3D11 1.20 and D3D12 0.48 % at 240); 30, 75, 90
and 239 lie between those. The 4K display at hand runs at 60 Hz, so above 60 fps these figures come from frame times only, not from a
picture on a 4K screen.

The cap of 360 (a frame has 2.78 ms):

| Resolution | D3D11: late, card per frame | D3D12 | Vulkan |
|---|---|---|---|
| 2560x1440 | 0.93 / 2.22 %, 1.7 ms | 1.05 %, 1.4 ms | 1.10 / 1.06 %, 0.9 ms |
| 2880x1620 | 0.93 %, 1.9 ms | 2.16 %, 1.7 ms | 1.59 %, 1.0 ms |
| 3200x1800 | 3.30 %, 2.2 ms | 1.48 %, 1.8 ms | 7.42 %, 1.2 ms |
| 3840x2160 | 24.7 %, 3.1 ms | 6.02 %, 2.4 ms | 9.12 %, 1.7 ms |

"Card per frame" is the time the graphics card worked for the game (D3DKMTQueryStatistics); in all these runs a browser and the desktop took
another 8 to 12 % of it. At 3840x2160 D3D11 needs more than a frame has: the card is the limit. D3D12 and Vulkan are within the budget, and
with the others under 1 % both held 360 fps at 3840x2160. Those two runs also recorded where the threads were, which does not make them faster.

## Finished build with the HD textures

`out/build/merged/bin` of 24 December 22:40 with its renderer modules, watched from outside through the game's own frame counter. HD textures:
851 images, all found by the port. Fight (L03_A5), 2560x1440, late frames in steady play in percent, two runs each:

| Cap | D3D11 without / with | D3D12 | Vulkan |
|---|---|---|---|
| 60 | 0, 0 / 0, 0 | 0, 0 / 0, 0 | 0, 0 / 0, 0 |
| 120 | 0, 0 / 0, 0 | 0, 0 / 0.08, 0 | 0.08, 0 / 0, 0 |
| 240 | 0.07, 0.10 / 0.30, 0.08 | 0.03, 0.03 / 0.03, 0.07 | 0.18, 0.03 / 0.03, 0 |
| Video memory, MB | 193 / 267 | 207 / 281 | 286 / 350 |

First 10 s after the load at 60, without the frame that ends the loading: 3 to 5 frames of about 590 are late, with or without the textures.
3840x2160 at 60 with the textures: 0 % late in steady play with D3D12 and Vulkan, 471 and 587 MB; D3D11 was not run.
The textures cost video memory and no measurable speed. In these runs a browser used about 5 % of the card and the desktop 8 %.

## Late frames right after a load

L03_A5 at 3840x2160 and 60 fps, first 5 s, three runs each, nothing else on the card: Vulkan 4 of 291 frames late (1.4 %), D3D12 2 of 287
(0.7 %). An earlier 2.7 to 3.1 % for Vulkan did not appear again on a quiet computer; with a loaded processor 1.8 to 3.4 % did.

| Seconds after the start | Vulkan | D3D12 |
|---|---|---|
| 0.04 | 40 ms | |
| 0.13 to 0.17 | 130 ms | 133 ms |
| 0.20 to 0.24 | 27 ms | 105 ms |
| 1.25 | 29 ms | |
| 8.35 | 28 ms | 28 ms |

In Vulkan's long frames of the first 5 s the game waits for the render thread (`WaitResource`), and that thread is in the shader compiler,
with HLSL and `-spirv` on its stack. D3D12's first long frame is the same wait (`ShaderBuilds::Code`, 103 of 120 ms); its second is
spent in Windows or the driver, not analysed. Vulkan's own pipeline cache alone does not help.
Draws of a single quad or less wait for their shader even with `async_shaders` on (`EnsurePipeline(k, count <= kQuadVertices)`). The frame at 8.35 s is late with every renderer; its cause is not known.

Fixed: compiled shaders are kept in `shadercache\<exe>_<renderer>.shaders` (`sdk/runtime/gpu/shader_store.*`), by the hash of their source. The
file starts again when the compiler's DLL changes, what is damaged in it is left out, and deleting it is safe. L03_A5 at 3840x2160 and 60 fps,
late frames in the first 10 s including the one that ends the load, which is all that is left:

| | first run, nothing kept | later runs, two each |
|---|---|---|
| D3D11 | 4 of 587 | 1 of 600, 1 of 600 |
| D3D12 | 4 of 586 | 1 of 600, 1 of 600 |
| Vulkan | 6 of 591 | 1 of 600, 1 of 600 |

Compiled shaders alone do not make a pipeline: on D3D12 the first draw with a new pipeline kept the last picture on screen until a build
thread had made it, in every run. The pipelines a run draws with are now also kept (`<exe>_d3d12.pipelines` and `.passes`, in the same folder) and
made on half the build threads as the next run starts, those with the antialiasing that is set. The first time an effect is ever drawn, it still waits.
Ultra at 2560x1440 on the RTX 3080, 22 s of play in three levels: the longest frame was 18 to 56 ms in the first run and 10 to 14 ms in the
second without ray tracing (limit 240), 21 to 57 ms and 16 ms with all of it on High (limit 120). The average hardly changes.

## Ray tracing where it costs the most

With all of it on High two of those levels held 120, L03_A5 did not: with a wall close to the camera the card took 9.1 ms a frame, and 8.3 are
there. With a frame rate cap the renderer now takes the card's time for each frame (`sdk/runtime/gpu/ray_budget.h`) and traces half of High's rays, as many as
Low, or those on a grid a third instead of half as fine as the picture a side, while the load is over 88 %, and all of them again once it stayed under 68 %. Until 31 December 2026 only Ultra
did, so a cap set by hand (Custom) had no help. Without a cap all rays are traced. D3D12 only, as ray tracing is. The log's "frames:"
lines tell the card's time, by how much the rays are lowered, and how many of the late frames were the card's: the others are the processor's.

At 1440p with FSR 3 Quality and all of it on High the card needs 5.6 to 6 ms a frame in L03_A5, L05_A1 and L06_A2 with all rays and 4.1 to
4.6 ms with the fewest, where 240 fps allow 4.17. What is left then is mostly the scene itself, FSR 3 and building the ray structures, so
those are built side by side and the passes that trace overlap.

## Short spikes: another program on the graphics card

In most runs 30 to 40 frames a second took some 3 ms longer, on a 30/60 Hz clock, with every renderer and at every resolution. The game then
waits for the render thread, which waits inside Windows or the graphics driver. The runs with a record of the graphics card's use
(fight, 2560x1440, no cap):

| Run | Use by a browser / the desktop | Late |
|---|---|---|
| D3D11 | 25.5 / 17.0 % | 17.2 % |
| D3D12 | under 0.3 / 0.5 % | 0.34 % |
| Vulkan | 0.4 / 1.1 % | 0.84 % |

At 3840x2160 and a cap of 360: D3D12 6.02 % late with both at 14 %, 0.29 % with both under 1 %; Vulkan 9.12 and 0.54 %.

Earlier runs of D3D12 and Vulkan without that record had 6.7 and 6.6 %. So the spikes go away when the browser does not draw; that they come from
it is the likely explanation, not a proof, as nobody switched it on and off for a test. D3D11 has not been run without them.
Both results over 2 % at a cap of 360 come from runs with spikes.

Build measured: `out/build/highfps`, a copy of the sources from about 05:50 on 24 December 2026 with the fixes and a
frame recorder, from before the renderers became separate modules. A frame is late when it takes over 1.5 periods. CPU time is that of all threads and includes up to 2 ms of active waiting per capped
frame. A run marked `[queue] slowed` or `[queue] paused` is not valid.
