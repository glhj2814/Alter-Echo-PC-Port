# Optional AI-upscaled HD textures

An optional install in the launcher ("HD textures"), off until the player installs it. Code: `launcher/src/core/hd_textures.*`.

- **Made on the player's PC.** Upscaled textures are still the game's art, so no pack is ever published or downloaded.
  The launcher downloads the upscaler and runs it over the player's own copy (folder or ISO).
- **Loading** (`sdk/runtime/gpu/texturedumper.*`): `textures\replacement` beside the exe, a `.dds` or `.png`
  whose name holds the texture's 16-digit key, any resolution, setting `custom_textures`. The key hashes level 0, size,
  format and palette. Cube maps, volumes and linear textures (movies) are left alone.
- **Upscaler:** Real-ESRGAN ncnn Vulkan, https://github.com/xinntao/Real-ESRGAN release v0.2.5.0,
  `realesrgan-ncnn-vulkan-20220424-windows.zip`, 45,474,481 bytes, SHA-256 pinned in the launcher. Model project
  BSD-3-Clause, program MIT. Model `realesrgan-x4plus`, x4. Needs a graphics card with Vulkan.
- **Models:** this improves the textures on 3D models, not their shapes. An image upscaler cannot add polygons.

## What the install does
1. Reads every texture from `clf`, `orf`, `rad`, `tga` and `off`, and works out its key.
2. Leaves out what gains nothing: sides under 16 pixels, flat and soft pictures, keys the player already replaced, and the
   controllers' buttons (`xbox_buttons_*`, `ps2_buttons_*`), which the port draws itself.
3. Adds a 16 pixel border, wrapped or stretched by what the edges look like, and upscales color and alpha separately.
4. Gives the grain back to nearly grey level textures, and the same correction to results that drifted (glows, small letters).
   A result much too far from the original is dropped.
5. Writes BC7 `.dds` with mipmaps (own small encoder, mode 6 only). Menu, HUD, effect and font pictures get them only down to
   the original size. Where alpha was 0 all around it stays exactly 0: the health bar draws one picture solid wherever it is not.

It works in `textures\hd_work` and moves the result to `textures\replacement\~hd` in one step, so a cancelled install leaves
nothing new. `manifest.txt` there lists each file with its hash. Remove deletes only files that are still as they were made.
If `custom_textures` was off, the install turns it on and Remove turns it off again.

**Two sizes** (28 Dec 2026), picked in the launcher as "Made for":
- `1440p`: every texture x4. The same set, with the same first line in `manifest.txt`, as launchers before made.
- `4K`: x8, but x4 where x8 would pass 4096 pixels. The corrected x4 result is halved, upscaled
  once more and corrected against the x4 result. Alpha is held to the original's empty parts again.
- Tried on 27 textures: corrected against the original, whose pixels are 8 wide there, the second pass showed blotches on cloth and
  painted suits. On nearly grey textures a whole second pass drew hairline cracks and doubled edges, so there it adds only what is
  finer than the x4 result, up to 0.1 of its contrast.

**Why x8, measured** at 3840x2160 in nine levels (28 Dec): screen pixels one original pixel covers, by the axis the mipmap is picked by.

| Kind | Half of it at least | A tenth at least | After x4 | After x8 |
|---|---|---|---|---|
| Levels and characters, 89 % of the picture | 9.2 | 22.6 | 2.3 | 1.2 |
| Effects, 9 % | 17.1 | 48.5 | 4.3 | 2.1 |
| Health bar and other displays | 4.6 | 4.6 | 1.2 | 0.6 |
| Letters | 4.4 | 6.5 | 1.1 to 1.6 | 0.6 to 0.8 |
- Recommended by the card's memory (from 5.5 GB) and the chosen resolution (above 1440 lines). With the other size installed the
  page offers Update; an installed 4K set is never recommended away.
- **Update:** the new set is made while the old one stays in use. Then `~hd` becomes `~hd_old`, the new one moves to `~hd`, and the
  old files go if they are still as they were made. The launcher ends or takes back a swap that was cut off when it next starts.

**In the game:** at most 6 MB of loaded images go to the graphics card between two frames. Where the title uses no mipmaps, a
replacement's own levels down to the original size are used, so a finer picture does not flicker on a smaller screen.

**Speed, 28 and 29 Dec 2026**, RTX 3080, D3D12, SMAA, no ray tracing, 14 s of play each:

| Late frames | No set | x4 | 4K set |
|---|---|---|---|
| 1440p, 240 fps cap: L05_A1 / L06_A2 / L03_A5 | 0.33 / 0.21 / 0.36 % | 0.24 / 0.27 / 0.42 % | 0.36 / 0.15 / 0.30 % |
| 4K, 60 fps cap, the same levels | 0.12 / 0.12 / 0.36 % | | 0.36 / 0.24 / 0.48 % |
| 1440p, L05_A1 at 60 / 120 / 144 fps | | | 0.12 / 0.36 / 0.25 % |
| 4K, L05_A1 at 120 / 240 fps | - / 0.24 % | | 0.24 / 0.33 % |

At most 270 MB more graphics memory than without a set in these levels. No longer frames while a level opens.

**The 4K set** made from an x4 one on 28 Dec: 849 textures, 1.2 GB, about 17 minutes of work with 4 processor threads.

By hand: `hd_run list|install|remove <exe dir>`. The full set, 2026-12-24: 899 textures found, 874 made,
311 MB, 3 minutes with 4 processor threads, up to 10 beside other heavy work. ISO and folder give the same list.

**Keys checked:** a game run through two levels and the menus wrote out 268 textures (`dump_textures`); 219 are in the list.
48 of the rest are made while the game runs (light ramps, noise). One, a 64x512 strip of fire colors, was not found in the files.

## Where the textures are
Worked out from the files and the loader (sub_0010A410, sub_0010A5B0) and decoded for every level. Little endian.

**Levels, characters and objects:** 575 different images in 14,930 uses, 15.7 million pixels, nearly all 8 bit with a palette;
most are 128x128, the largest 1024x128. They are in `OTS` blocks inside the mesh chunks:
- `OTS`, u16 version (4), u32 n, n bytes of names (each ends in 0), u32, then chunks: tag, u32 size, data; `DNST` ends them.
- The `TXBX` chunk: u16 materials, u16 images, then
  - a material: u32 name offset, three bytes, i32 image, u8 k, k times i32 (its smaller mipmaps), i32 palette image or -1
  - an image: u32 width, height, bits a pixel, offset
  - u32 data size, the data. Most images start with `SWIZ`, then the pixels as the console has them: swizzled, B G R A
- The images without `SWIZ` are plain rows, colors and palette R G B A. The game swizzles them and swaps red and blue. About 20
  skies, clouds and gradients.
- A palette is a 16x16 image of 32 bits.

**Effects, menus and icons:** ordinary TGA files, nearly all behind their name: name, 0, u32 size, file. They are in the levels'
`PTGA` chunks, in the radio messages (`rad\*.rad`: portraits and frame) and, with the name in 64 bytes, in the `RTEX` chunks of the
two `orf` files. Those two tags are stored backwards (`AGTP`, `XETR`). The button pictures are files in `tga`. The game turns these into textures itself (sub_0009BF40):
- A size that is no power of two is put into the next one, with zeros (palette color 0) around it.
- The code can also give a picture a new palette on the way, which changes its key. No dumped picture showed it so far.

**Fonts:** `off\*.off`, pages of 128x64, 8 bit, where palette color i is white with alpha i. They are replaceable like the rest.

Many level textures are nearly grey: their color comes from the vertices.

## The game's own look (asked for 2026-12-24)
Alter Echo is painted science fiction: airbrushed faces and suits, pale level textures colored by the vertices, flat sharp signs and
letters. The HD art must stay so. The upscaler drew black lines and grids where pale textures only hint at them. `LimitNewDetail`
keeps what it adds to a plain enlargement below 0.2 of the original's contrast on nearly grey level textures, 0.35 elsewhere.
`work/hdtex/style_check.py` lists the textures with the most invented detail.

## Trial, 2026-12-23
Eleven textures, x4, wrapped by 16 pixels: `realesrgan-x4plus` took 4 s and looks right on faces, suits and the title art.
`realesrgan-x4plus-anime` draws outlines that are not there. Both lose the grain of rock textures. Adding back the difference
between the original and the shrunk result, three times, restores it. The downloaded zip has SHA-256
abc02804e17982a3be33675e4d471e91ea374e65b70167abc09e31acb412802d.
Do that fully for the nearly grey level textures only. On faces and suits it also brings back jagged edges, so there little or none.

## Audio and video (asked for 2026-12-23)
The optional install also covers movies and sounds, each its own choice in the launcher.
- **Movies:** 58 Bink files, 29.8 minutes, 53,488 frames, 747 MB. 45 are 288x160, the rest 640x480 or 720x480.
- **Sounds:** 979 `XVAG` and 1 `RIFF` file in `xvg`, 1,165 `XMU ` files in `xmu`. The u32 at offset 16 looks like the sample rate: big-endian in `XVAG` (965 at 11,025 Hz, 11 at 22,050, 3 at 44,100; 8 MB), little-endian in `XMU ` (all 48,000 Hz; 604 MB).
- **Still needed:** a replacement path in the game for both, a movie format to write, and an audio model. No audio model has been chosen or downloaded; ask the user first.
