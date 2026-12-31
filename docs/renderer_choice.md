# Choosing the renderer

The game draws with Direct3D 12, Direct3D 11 or Vulkan. Each is a DLL of its own, and a player installs the one they want.

## The files

| Where | What |
|---|---|
| `renderer_store\<name>` | all three, as the release brings them; `<name>` is `d3d11`, `d3d12` or `vulkan` |
| `renderers\<name>` | the installed ones: the game loads, lists and offers only these |
| `renderers\default.txt` | the player's first choice, for a `settings.toml` without a renderer and `--reset-pc-settings` |

`AlterEcho_<name>.dll` draws with the runtime's functions in `AlterEcho.exe`, so the two must come from the same build. Both
hold a hash of the headers they share, and the game refuses a DLL with another. The Vulkan folder also has
`dxcompiler.dll`, the only one that uses it.

The player's PC cannot compile a renderer: the bundled clang has no Windows SDK headers, and the SDK may not be passed on.
That is why the release holds them ready made.

`launcher\src\core\renderers.cpp` installs and removes them. It copies beside the target and renames, so a failure or a
power cut leaves the old ones; the last one is never removed. An update replaces the store and the installed ones together
and keeps the choice.

## The check of the PC

`launcher\src\core\pc_check.cpp` asks Direct3D 11, Direct3D 12 and Vulkan each in a process of its own (the launcher with
`--probe`), so a driver that crashes or hangs counts as not working and nothing else is lost. It reads the graphics cards,
their own memory, the driver version, the Direct3D feature levels, the shader model, the Vulkan version and what
`sdk\runtime\gpu\vulkan.cpp` needs of a device, and the version of Windows. Nothing is written or sent.

With more than one card the first is used, in Windows' order by performance, as the game itself does.

It does not look at HDR or the refresh rate: they do not change which renderer is right. Nor at Windows N: what those
editions lack is for playing media, which no renderer uses.

## The rules

They are the table `Rules()` in `pc_check.cpp`, the first that fits wins. The player always decides.

| Rule | When | Recommends | Evidence |
|---|---|---|---|
| `wine` | Wine or Proton, and Vulkan runs | Vulkan | reasoned: DirectX is translated to Vulkan there |
| `no-d3d12` | DirectX 12 does not run, DirectX 11 does; also before Windows 10, and when the checks failed | DirectX 11 | follows from what runs |
| `no-directx` | neither runs, Vulkan does | Vulkan | follows from what runs |
| `integrated` | the card shares the PC's memory | DirectX 11 | measured on one: Intel UHD 770, below |
| `old-card` | DirectX 12 feature level below 12_0 | DirectX 11 | reasoned: cards from before DirectX 12, whose drivers were made for 11 |
| `little-memory` | less than 1.5 GB of its own | DirectX 11 | reasoned: its driver moves textures out when memory runs short, with DirectX 12 the game would have to. The limit comes from a measurement: the game takes up to 0.43 GB with DirectX 12 at 3840x2160, before MSAA and replacement textures |
| `modern` | everything else | DirectX 12 | measured on one: RTX 3080, below |

Vulkan is never recommended on Windows while a DirectX renderer runs. It was not the fastest on either card, takes the most
memory, and right after a level loads it had the most late frames: 0.50 and 0.85 % in the first 10 s where the others had
0.33 and 0.51 %, and up to 3.1 % against 0.7 % in earlier runs. If no renderer runs, none is
recommended and the page says why.

No AMD card, no Intel Arc, no card older than the two here, no Windows before 11 and no Wine was available. The rules for
those are reasoned or follow from what the drivers say they can do.

## Measurements

All in L02_A1 with the same scripted input for 34 s, on an i9-12900K, Windows 11, alone on the PC. A frame is late when it
takes more than 1.5 times the period of 60 fps.

Intel UHD 770 (driver 31.0.101.3616), one run each. The window was on the other card's screen, which costs all three the same copy:

| | 1280x720 | late | 1920x1080 | memory at 1080p |
|---|---|---|---|---|
| Direct3D 11 | 20.7 ms | 5.0 % | 43.2 ms | 306 MB |
| Direct3D 12 | 22.5 ms | 23.7 % | 47.7 ms | 331 MB |
| Vulkan | 20.9 ms | 4.0 % | 42.5 ms | 379 MB |

None of them holds 60 fps there: such a PC needs a lower render resolution or frame rate.

RTX 3080 (driver 32.0.16.1088), 640x480 without a frame rate cap, so the processor sets the pace; mean of two runs. "One exe" is
the version before the renderers became DLLs:

| | DLL | one exe |
|---|---|---|
| Direct3D 11 | 1.50 ms | 1.46 ms |
| Direct3D 12 | 1.42 ms | 1.40 ms |
| Vulkan | 1.48 ms | 1.53 ms |

The DLLs cost Direct3D 0.03 to 0.04 ms a frame, 0.2 % of the time a frame has at 60 fps.

[high_frame_rate.md](high_frame_rate.md) compares the three on the RTX 3080 at 3840x2160: at a cap of 60 none has late frames in steady
play; without a cap DirectX 12 reaches 435 and 314 fps in its two levels, DirectX 11 341 and 250, Vulkan 338 and 297.

The same comparison at 3840x2160 with a cap of 60, one run each, late frames in the 34 s and in the first 10 s after the load:

| | DLL | one exe |
|---|---|---|
| Direct3D 11 | 0.05 %, 0.33 % | 0.05 %, 0.17 % |
| Direct3D 12 | 0.05 %, 0.33 % | 0.05 %, 0.17 % |
| Vulkan | 0.35 %, 0.17 % | 0.25 %, 0.17 % |

Each difference is one or two frames, which one run cannot tell from chance.

## Graphics presets

The rules are in `sdk\runtime\app\presets.cpp`, compiled into the game and the launcher, so both pick the same. A new player
starts with Automatic, which is worked out again at each start and after a change of monitor or resolution. A settings.toml
without `graphics_preset` is never changed by itself.

| Preset | Anti-aliasing | Filtering | Render scale | Frame rate cap | HD textures, movies (only when installed) |
|---|---|---|---|---|---|
| Low | Off | 4x | 75% | 60 | off |
| Medium | SMAA | 8x | 100% | refresh rate | on |
| High | MSAA 4x and SMAA | 16x | 100% | refresh rate | on |
| Ultra | MSAA 8x and SMAA | 16x | 100% | the rate this PC holds, see below | on |
| Max | SSAA 2x | 16x | 100% | refresh rate | on |

Ultra looks for a steady rate rather than a high one: the refresh rate where the score below is 1 or more, else its half, its
third and so on, but not under 60. Each frame then stays on the monitor for the same number of refreshes. Ray tracing counts, so
turning it on lowers the rate: on the RTX 3080 at 2560x1440 and 240 Hz from 240 to 120, and with FSR 3, which traces fewer pixels, back to 240. The settings file keeps "refresh rate", and
the menus show what it stands for. A frame rate cap set by hand is kept and makes the preset Custom.

The score is the card's speed (RTX 3080: 100) for the pixels a second the monitor shows; 1 is an RTX 3080 at 2560x1440 and
240 Hz. Below 0.65 the aim falls to 120 and then 60 frames a second. Up to 4 processor threads aim at 60 at most, up to 8 at 120.

| Rule | When | Picks |
|---|---|---|
| `slow` | score below 0.65 even at 60 | Low, with a render scale of 50 to 100% by the score |
| `integrated` | part of the processor | Medium |
| `little-memory` | less than 2.9 GB of its own | Medium, without HD textures |
| `unknown` | not in the table of cards | Medium; its speed is guessed low, from its memory |
| `plenty` | score from 2.5, and memory | Max |
| `strong` | score from 1, and memory | Ultra |
| `good` | score from 0.8 | High |
| `fits` | everything else | Medium |

No preset turns ray tracing on. With it on, Automatic takes the speed it leaves: half with all four settings on High, 57% from
4K on, more with less of it (estimated), and aims at 120 or 60 frames a second as soon as the score falls below 1. On the RTX
3080 with Ultra and the HD textures, three levels, 22 seconds of play each:

| All ray tracing on High | Frames a second | Late frames | Longest pause |
|---|---|---|---|
| 2560x1440, cap 120 | 118.0 to 120.0 | 0.27 to 0.62% | 74 ms |
| 3840x2160, cap 60 | 59.9 to 60.0 | 0.17 to 0.25% | 72 ms |
| 2560x1440, cap 144 | 135.0 to 140.4: not held | 0.23 to 0.43% | 57 ms |

Memory means 3 GB, or 0.9 GB for each million pixels if that is more.

Measured: the RTX 3080, and the UHD 770 above, whose 45 million pixels a second set the 0.65. Every other card's speed is an
estimate from its usual distance to the RTX 3080 in benchmarks; the processor and memory limits are reasoned.
