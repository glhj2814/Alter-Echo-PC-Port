# Alter Echo (Xbox, USA) architecture map

Single source of truth for reverse engineering. Function names are in `symbols.json`; regenerate them with
`tools/analysis/script_api.py`. Addresses are guest virtual addresses in `default.xbe`
(SHA-256 `22d264d3efa59ddfbbbe81bd2981953251616ab481065576cb20b7a2b2aec4ae`). No game code or data belongs in this file.

## Target
- Title ID 5451000F, built 2003-07-03, base 0x10000, entry 0x561A2, XDK 5233 (D3D8, D3DX8, DSOUND, XAPILIB, LIBCMT).
- One executable plus 314 script DLLs inside the level files (see Level scripts). No packing or encryption. 111 kernel imports, thunk table 0x1B2F00.
- Bink is linked in (BINK* sections). The code and strings still use PS2 `.PSS` movie names; files are `.bik`.

## Boot
| Address | Role |
|---|---|
| 561A2 | entry, creates the main thread |
| 5612E | main thread, calls main |
| 52E20 | main: critical section, 11DC70, 52D90 (console flags), 164F0 (launch flags), 17C10 |
| 164F0 | launch flag parser |
| 17C10 | main loop, never returns |
| 17B20 | loop init, stores the frame step 0x3C88AB86 (0.016683 s, 1/59.94) and queues state 1 |
| 176F0 | takes queued state changes, the highest priority wins, then calls exit and enter handlers |
| 17850 | request a state |
| 17420 | get a state's data block |
| 17890 | runs instead of the state when object + 0 is set; loads disc_icon.tga and no_icon.tga (disc error screen, inferred) |
| B56B0 | new game: state 0x21 (movie) with intron, returning to state 0x1A, level L00_A1 |
| B24C0 | extras menu: movies AE_STORY, MAKE_OFN, SOUNDOFN, L2_MUS_N, L4_MUS_N, ATTRACTN and two more |
| B5750 | main menu update (inferred) |

## Screen states
Tables of 40 entries: update 0x1CA380, enter 0x1CA420, exit 0x1CA4C0, priority 0x1CA560. State 0x21 plays a movie.

| State | Priority | Update | Enter | Exit | Strings used |
|---|---|---|---|---|---|
| 0x00 | 1 | 00000000 | 00000000 | 00000000 |  |
| 0x01 | 8 | 0001D4A0 | 00079130 | 00079130 |  |
| 0x02 | 8 | 0001F980 | 00079130 | 0001F9A0 |  |
| 0x03 | 8 | 0001FB60 | 0001FC60 | 00079130 |  |
| 0x04 | 8 | 0001FDA0 | 00079130 | 00079130 |  |
| 0x05 | 8 | 0001FD90 | 00079130 | 00079130 |  |
| 0x06 | 8 | 0001D480 | 00079130 | 00079130 |  |
| 0x07 | 8 | 0001F970 | 00079130 | 00079130 |  |
| 0x08 | 8 | 0001FDB0 | 0001FDC0 | 00079130 |  |
| 0x09 | 8 | 00019C10 | 00019D40 | 00019D00 | CMenuSystem |
| 0x0A | 8 | 000B50C0 | 000B4880 | 00079130 |  |
| 0x0B | 8 | 00019060 | 00019080 | 00079130 |  |
| 0x0C | 8 | 000B5B60 | 000B5CA0 | 000B5CF0 |  |
| 0x0D | 8 | 000B5F50 | 000B5F70 | 000B5F90 |  |
| 0x0E | 8 | 000B5ED0 | 000B5EF0 | 000B5F10 |  |
| 0x0F | 8 | 00079130 | 00079130 | 00079130 |  |
| 0x10 | 8 | 000B4410 | 000B4540 | 000B46E0 |  |
| 0x11 | 8 | 00079130 | 00079130 | 00079130 |  |
| 0x12 | 8 | 000B5E50 | 00019080 | 000B5E70 |  |
| 0x13 | 8 | 00079130 | 00079130 | 00079130 |  |
| 0x14 | 8 | 00079130 | 00079130 | 00079130 |  |
| 0x15 | 4 | 0001D110 | 0001D230 | 0001D160 |  |
| 0x16 | 8 | 000B5DC0 | 000B5DD0 | 000B5E10 |  |
| 0x17 | 8 | 00000000 | 00000000 | 00000000 |  |
| 0x18 | 8 | 00000000 | 00000000 | 00000000 |  |
| 0x19 | 8 | 0002CEC0 | 00025CF0 | 00079130 |  |
| 0x1A | 8 | 0001D630 | 0001DCF0 | 0001DC10 | loadingBG.tga, reticle.tga |
| 0x1B | 8 | 0001F530 | 0001F700 | 0001F610 | shift_bg_01.tga, loadingBG.tga, reticle.tga |
| 0x1C | 8 | 0004F780 | 00079130 | 0004F900 |  |
| 0x1D | 8 | 0001DEE0 | 0001E030 | 0001DFB0 |  |
| 0x1E | 8 | 0001FDE0 | 00079130 | 00079130 |  |
| 0x1F | 8 | 00019BC0 | 00019710 | 00019740 |  |
| 0x20 | 2 | 000190B0 | 00019300 | 00019330 |  |
| 0x21 | 8 | 000B5D20 | 00019080 | 000B5D50 |  |
| 0x22 | 8 | 000193A0 | 00019540 | 000195A0 |  |
| 0x23 | 8 | 00019360 | 00019390 | 00079130 |  |
| 0x24 | 8 | 000B2780 | 000B28B0 | 000B28F0 |  |
| 0x25 | 8 | 0001D410 | 0001D460 | 00079130 |  |
| 0x26 | 8 | 0001A150 | 0001A180 | 00079130 |  |
| 0x27 | 8 | 0001D520 | 0001D580 | 00079130 |  |

## Script API
730 names at 0x1E4E08, 730 addresses at 0x1E5978, count at 0x1E5970. The first two, Alloc (12AB90) and Free (12A9D0),
are zero in the file; start-up code at 166590 copies them from 0x1E64E0. Checked with `_strncpy`, `_memcpy`
and return types (122 of 125 simple functions agree). 18 debug functions all point at the empty stub 0x79130.

## Level scripts
Each `clf/*.clf` level and `orf/preload_data_xbox.orf` holds scripts as ordinary relocatable PE DLLs (base 0x10000000):
2,918 copies, 314 different ones, each with a unique build time in its header.

| Address | Role |
|---|---|
| 12A100 | loads one script, calls its export DLLFixupNames(count, addresses, names, stub 12A090) |
| 11DEB0 | finds or loads a DLL by name, reference counted, 128 slots |
| 11D860 | reads the PE; packs the sections by file size, not by address; 11DA71 computes the load address |
| 11D1C0 | applies the relocations |
| 11D0E0 | finds an export |

A script starts with 730 int3 slots of 5 bytes. DLLFixupNames overwrites each with a jump to the game function of that
name. Four scripts have a .data section larger than its file size, so its end overlaps .CRT or .reloc, on the console too.

The port recompiles them for fixed addresses 0x600000 to 0x1805000. `tools/scripts/script_image.cpp` finds them in the
game's folder or disc image, relocates and links them, and writes three files, all derived from the game, so never shipped
or committed:

| File | Use |
|---|---|
| default.xbe | the game plus the scripts as sections SCRIPTC and SCRIPTD, only for `xbe_recomp` |
| default.xbe.entries.toml | the scripts' entry points, `xbe_recomp --include` |
| script_table.h | build time, address and size of each script, compiled into the game code DLL by `src/code/script_table.cpp` |

`src/game/scripts.cpp` reads the table from the DLL and makes the game load each script at its address, found by its
build time. The executable holds nothing from the scripts. The tool runs in two places: the source build (CMake, output in
`generated/game`) and a release's first start (`[prepare]` in `config/game.toml`, `sdk/runtime/app/game_code.cpp`, output
in `compiler/work`). `AlterEcho_built.txt` beside the DLL records what it was built from: the executable, the xbe, and the
tool with the size and time of every clf and orf file. A change in any of them builds the DLL again; without the compiler
folder only the first two are checked.

## Story scenes
| Address | Role |
|---|---|
| 547DB8 | the player of conversations: +0x58 on, +0x68 scene, +0x6C shot (-1 not begun), +0x70 the shot's time, +0x78 to 0x80 its voice. Scene n is at [+4 + n*4]: id, +0x10 shots, +0x1C the shots (0x8C each, +0x10 waits for the voice), +0xA6 seen |
| 14B1D0 | its frame, the last of a scene's drawing but some texts; 149B50 asks whether a shot is over, 14AB40 starts the next, 149CF0 ends the scene |
| 1E4A7C | the black bars: 0 off, 1 coming, 2 on, 3 going. They lock the player (CD720, 42C2B4) and are what a scene without a conversation has |
| 427128 | the level's scripted cameras, +0x4D84 is 3 while one plays: BFEF0 starts, BF9F0 steps, BF760 ends |
| 103FB0, 103E50 | plays a film; asks between two frames whether to go on |

The level's script is told of it all and does the rest: 0x188 and 0x189 bars on and off, 0x182 and 0x183 a camera begins and ends, 0x215 a shot
begins, 0x190 a conversation is over, 0x213 before that when it was skipped, 0x105 a timer. Scenes are chains of these, up to the change of level.

The original skips a conversation, not a camera, with one press of Y, and only one already seen. It ends it with 149CF0, so the messages of the
shots left never come. Nine levels do things on such messages without looking for 0x213: L01_A2, L02_A3, L02_A4, L03_A5, L04_A6, L06_A2, L06_A6,
L09_A8 and L00_A5; others look for it, but not for each scene. So `src/game/skip.cpp` does not end a scene but lets it run on fast: the frame's
length is set to 1/30 s after 5C8C0 has measured it, voices are stopped and a shot lasts as long as its cameras, sound and motors are off, and
the renderer neither draws nor shows nor waits (`gpu::g_unseen`), the last picture shown being black. That lasts until the bars, the
conversation and a camera that holds the player are gone (the last boss is fought under one that does not), the level ends, or for 20 s at most. No script uses the code for action cinematics (14C790, 0x214).

## Launch flags found
`-16x9 -allmorphs -allowskip -bypass -cons -noai -nobars -nocons0 -nodms -noerrorconsole -nohighlod -nomovies -nomusic
-noscriptwarning -noshake -nosoundpaging -oldscripts -startslew -useclf -useulf`
`-16x9` sets byte 3 of the options object. It widens the view and squeezes it into the 4:3 frame (seen in L02_A1), so it needs a 16:9 window.
A bare word is the level Start Game opens (flag 0x1E7B76, name 0x1E7B7B). The options object is at 0x1E7B68. The released
main() passes no arguments; the port passes those after `--game` (`src/game/launch_args.cpp`).

## Porting notes
- 5C8C0 waits for the vertical blank by polling D3DDevice_GetRasterStatus (169700) while loading.
- The frame step is variable: 5C8C0 measures the length of each frame and 43DB0 makes it the next step. 1/59.94 s is only the value at start. See high_frame_rate.md.

## Render targets and output size
Set `XBE_PERF=1` to log each target the renderer makes with its console size and drawn size. The game makes the same ones
in all levels tried (L00_A1, L00_A4, L02_A1, L03_A5, L04_A2, L06_Master, L08_A2), title, movies and pause:

| Target | Used for | Console | 1080p | 4K 16:9 | 4K 4:3 |
|---|---|---|---|---|---|
| 83D98000, 83EC4000 | screen buffers: scene, HUD, text, menus, movies | 640x480 | 1920x1080 | 3840x2160 | 2880x2160 |
| 83C6C000 | their depth | 640x480 | 1920x1080 | 3840x2160 | 2880x2160 |
| 83A72000 | copy of the screen: full-screen effects, pause | 640x480 | 1920x1080 | 3840x2160 | 2880x2160 |
| 8381A000, 83946000 | the picture behind the pause menu, before and after it is darkened | 640x480 | 1920x1080 | 3840x2160 | 2880x2160 |
| 83B9E000 | character shadow | 448x448 | 1008x1008 | 2016x2016 | 2016x2016 |
| 8275A000, 8277F000 | shadows of further characters (L03_A5) | 192x192, 96x96 | 432, 216 | 864, 432 | 864, 432 |

- Sizes are at render scale 100 %. No target stays at console size; textures, fonts and movie frames keep the disc's,
  except where replacement textures or HD movies (docs/hd_media.md) are installed.
- Targets the size of the screen are also scaled to the width of a 16:9 frame (`ScreenStretch`); the others stay square.
- Pictures are carried over when the size, scale, antialiasing or renderer changes, since the game draws the one behind the
  pause menu only once. After a renderer change it is at 640x480 until the game goes on.
- 2D pieces end half a pixel before the next one starts, which upscaling showed as thin lines, such as a grid in L03_A5
  while an enemy shock wave passes the camera (a 10x10 grid of tiles); `QuadHlsl` closes them.
- L06_Master's green tint is the game's own: `L00_A4Glow_Composite` with 40 % of the colour kept, scale 1.24 1.24 1.00,
  added 0.12 0.12 0 and exposure 0.45. The drawn pixels match that sum.

## Antialiasing
- Play and story scenes (state 0x19) draw a frame in 2CEC0. All of the 3D picture, glow included, is drawn in 2CBF0; 2CD50 then draws
  films, fades, the display and texts. `src/game/antialiasing.cpp` posts `gpu::kSceneDone` as 2CD50 begins and the renderers run the
  `post_aa` passes there (`sdk/runtime/gpu/post_aa.cpp`: FXAA, SMAA 1x), so nothing flat is smoothed. Checked with the callers of each
  draw of a frame in L02_A1 and L03_A5: 323 to 348 draws before it, 18 flat ones after. The gun form's screen (state 0x16, 141770), the title
  and loading screens have no such point: MSAA and SSAA reach them, FXAA and SMAA do not.
- `msaa_alpha` makes the alpha test at each sample, by the pixel shader's coverage output. The game draws cut-out textures blended
  with a test of alpha >= 1 of 255 (12 levels looked at), so it hardly shows.
- `msaa_shading` runs the pixel shader for each sample. `ssaa` multiplies `render_percent`, no further than 200 % together.
- FSR 3 smooths edges from earlier frames: `docs/upscaling_and_frame_generation.md`.

## Ray tracing
- Four settings, all off by default (`sdk/runtime/gpu/raytracing.*`, Direct3D 12 with DXR 1.1 only), over the finished 3D picture at
  `gpu::kSceneDone`, before `post_aa`: `ray_tracing` (ambient occlusion), `ray_traced_shadows`, `ray_traced_bounce_light` and
  `ray_traced_effect_light`. All off makes nothing. `gpu::g_can_ray_trace` tells the settings page.
- Every solid draw of the picture (`KeepForRays`: writes depth, does not add) runs its vertex shader once more with the positions streamed
  out, and its colours and texture coordinates. The structure is built from that each frame (13 to 22 thousand
  triangles), in the camera's space. The projection comes back from the rows of c32 to c35. No list of names is needed: a program that
  picks a matrix for each vertex draws characters.
- Traced at half size a side, a third from 2000 lines on (shadows at full size), with the same directions in every frame, so nothing flickers without a temporal
  filter, which the title gives no motion for; blurs along the surface even it out.
- Most of a level is drawn blended, and so are layers laid just over it that hardly show. As solid ones those left dark slabs on the
  level behind them, so `sort` looks at the alpha of each blended triangle and rays pass those less than half solid.
- Occlusion: 3 or 8 rays, 60 units far. Bright pixels are not darkened (`kShadeHlsl`).
- Shadows: the title draws each character from straight above (perspective, about 90 units up) into a picture of its own, mostly at
  83B9E000, and lays that over the level. With the setting on those last draws are left out (`ShadowPictureOnLevel`), and rays go
  straight up to characters only (`casters_`: meshes the title draws into a shadow picture too, not moving parts of the level), as dark as the title's (27 to 36 %). Up is where most of the level's draws have it (`KeepUp`): single
  objects and characters are tilted. L02_A4, L09_A8 and others reuse the picture's memory for sprites at full strength, which are still
  drawn. Levels cast no shadow: their light is baked in. The title's own points of light (c75 to c81) cast none either: only some
  objects get them, mostly from the character that carries the light, so taking them from the level behind blackened L02_A4.
- Enemies are drawn into their shadow pictures with other meshes than their bodies have, so nothing tells the rays which bodies cast one
  (L01_A1: none of 12 match, of the player's 41 meshes 30 do). A picture of which no mesh was traced is laid over the level as in the title.
- `mark` finds at half size where a character may shade anything, and full size shadow rays go only there. The light it gives is the
  same: in three levels a handful of pixels differ. A third instead of half the size at 4K changes 0.4 to 0.7 % of the pixels by
  more than 8 of 255, on thin edges.
- Bounce light: a ray's hit has the colour the title gives it, texture times vertex colour, which holds the baked light. At most as much
  again as a surface already has.
- Path traced bounce light (`path`): more rays, each going on over up to three surfaces.
- Effect light: each additive draw up to 120 units in size is a light of its average colour. Larger ones are haze and sky.
- No reflections: in 40 levels and 4222 kinds of draw no texture coordinate is generated, there is no cube map, and only the hidden
  form's programs have a highlight. The title marks nothing as shiny, so a list of surfaces would have to be made up.
- The title draws whole areas: 60 % of a level's vertices drawn (the median) lie outside the view, so rays also find what is off screen.
- The pipelines, the shade's shaders and the 18 MB of vertices are made on a build thread (`RayTracing::Prepare`): the first traced frame
  took 60 to 70 ms for the buffers alone.
- Speed at 2560x1440 with SMAA on an RTX 3080, L05_A1 and L06_A2 in play, GPU ms a frame: off 1.4 and 1.7; one setting on Low 1.9 to
  2.1 and 3.0 to 3.1, on High 2.0 to 2.3 and 3.2 to 3.7; all on Low 2.4 and 4.2, all on High 3.1 and 6.0. One alone or all on Low hold
  240 frames a second in L05_A1; in L06_A2 all on Low make 220 and all on High 140, so 144 and 120 are their rates.
- With a frame rate cap, fewer rays are traced while the card has no time for High's (`ray_budget.h`, docs/high_frame_rate.md).
- With Ultra (MSAA 8x and SMAA), the HD textures and all on High the RTX 3080 holds 120 at 2560x1440 and 60 at 3840x2160
  (`docs/renderer_choice.md`).
- `XBE_RT_DEBUG` 1 shows the surfaces traced, 2 the light alone, 5 also lets rays pass blended triangles that face away. After a change to `raytracing.hlsl` run
  `tools/scripts/build_rt_shaders.py`. `XBE_RT_SPARE` 0 to 3 holds the rays at that many steps fewer, 3 with a coarser grid too.

## Test status
2026-12-23: all 51 level files started directly with `--game`, about 30 s of scripted play each: no crash, no logged error.
2026-12-25: all 51 again with the HD textures, the three renderers in turn, about 20 s each: no crash, no logged error.
Compared with xemu 0.8.141: boot, menu, start of the intro film, loading screen, L00_A1's opening scene and its first steps. Same timing (22 s
from the first subtitle to play), mean colour within 1 of 255, same radio message with the bright square at its opening.
Later levels were not compared with xemu; playing from start to end is not tested.
2026-12-25, played by the user for 15 minutes with sound (release zip, Direct3D 12, 8x MSAA, HD textures, two HD films): looks fine, the
controller vibrates on hits and attacks, saving, restarting and loading work. Not tried: a PlayStation controller.

## Controls and camera (2026-12-25)
- The pad object 0x1E94C4 holds the game's actions: 0 to 3 D-pad, 4 to 7 the face buttons, 8 white, 9 and 0xB the triggers, 0xA black, 0xC Start,
  0xD Back, 0xE left and 0xF right stick click, 0x10 and 0x11 the sticks. 2D2B0 reads a button, 2D3C0 a stick, 2D450 held, 2D4C0 just pressed. [G]
- The player is at [0x2500A0], its form at +8: 0x2719 sword, 0x2A59 gun, 0x2E57 stealth. State 0x42C310 is 0xD in a gun node. Blocking, absorbing
  and turning invisible all take action 8 or 0xE. The D-pad looks at a target (CEA30) or puts the camera behind the player (C1A50). [G]
- `src/common/keyboard.cpp` moves the buttons for the Modern controls (Arrange), above the player's bindings. A control held while the layout
  changes stays silent until it is let go.
- Camera object: mode +0x14 (2 walking, 3 gun node, 4 target, 1, 5 and 6 others), shown yaw, pitch, distance +0x68, wanted +0x90, target lock +0x142,
  yaw lock +0x143, view angle +0x5C. Each set has its center at +8 and its eye at +0x18. What it looks at is +0xD0, the picture's eye +0x18, its
  directions +0x28. +0x15A: it blends for a second from the picture kept at +0x15C, straight (C0A40). C0040 and C5770 take over from another camera. [G]
- C20A0 runs the camera of the mode each frame. C5EC0 is the walking one: C1F60 finds the point above the player to look at, C5CB0 takes the stick,
  C7460 eases, C1510 meets walls (and picks the original's pitch from four fixed ones), C5C30 turns the view. [G]
- 81B00 (from, to, player's number, radius, numbers to leave out, flags, result, 0x10) is the game's ray against the level and the things in it, as thick
  as the radius; +0x138 of the camera is the one that holds the near corners of the picture. The enemy the attacks go for is [0x1E36F8], by its number;
  flag 0x100 at +0x18 of an object is a fighter. [G]
- The Modern camera is `src/game/orbit_camera.h` (the rules, taken over from our Mark of Kri port, without any of the game's memory) and
  `src/game/camera.cpp`, which leaves C5EC0 running for the state it keeps and replaces its angles, easing and walls (with one at his back it rises over him and looks down). The locked target, the gun node,
  the scripts' cameras and Original are the game's own code. Every motion follows the real frame time, so it is the same at any frame rate and in slow motion.
- `tests/orbit_camera_test.cpp` tries the rules alone at 30 to 240 fps; its first lines say how to build it.
- `ALTERECHO_LOG_CAMERA=1` logs the Modern camera's angles, its distance and when it takes over.
