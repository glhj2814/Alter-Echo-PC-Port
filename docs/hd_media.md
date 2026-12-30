# HD video and HD audio (plan)

Two optional installs in the launcher, made on the player's PC from the player's own copy and never published.
The audio is built but not yet in the launcher; the movies' making and
their use in the game are built. *Tested* = run on this PC, *read* = from the decompiled code, *likely* = neither.
Trial files: `..\work\hdmedia` (scripts `decode.py`, `up.sh`, `mf.py`, `snd.py`, `band.py`).

## Movies: facts
**Files** (tested): 58 `BIKi` files. 13 are full-screen with one 48 kHz stereo track: 10 of 640x480 and 3 of 720x480
(ATTRACTN, MAY2K2N, SOUNDOFN), 49,245 frames. 45 are 288x160 without sound, 4,243 frames, 25 to 30 fps.

**The 45 small ones** are looping demonstrations of the player's moves (`pounce_NTSC`, `stormShot_NTSC`...), drawn in a box
on the View Moves screen (Pause > View Moves, state 0x16). Seen in the game (tested): the box shows about 311x152 of 640x480,
so about 1400x690 of a 4:3 picture 2160 lines high. None is a full-screen scene. 43 are named in
the game's table at 1E6630; `morphSpin` and `searingEyeSecondChoice` are not named in the executable.

| Address | Role (read) |
|---|---|
| 103FB0 | plays a full-screen movie from start to end: open, decode, draw, BinkNextFrame, loop on BinkWait |
| 6A200 | copies one frame to a texture (handle at renderer + 148C) and draws it |
| 1411B0 | the menu box: picks the movie, moves on by time at 1/29.97 s a frame whatever the file's own rate |
| 69D10, 69B60 | open and close a small movie: the whole file is in memory, opened twice (2A7398, 2A739C) |
| 6A100, 69C70, 69E90 | step, BinkGoto + decode + copy, and blend the last 11 frames into the first 11 for the loop |
| 19B990 / 19DBC0 | BinkOpen / BinkClose |
| 19D140 / 19D780 / 19DA00 | BinkDoFrame / BinkNextFrame / BinkGoto |
| 19C900 | BinkCopyToBuffer(bink, target, pitch, height, x, y, flags): the only way a frame leaves Bink |
| 19DE10 | BinkWait: keeps time from the clock and the sound track |

In the Bink object: width +0, height +4, frames +8, current frame +C, rate +14 / +18.
Movie textures are linear, so `texturedumper::Key` skips them.

**Tools on this PC** (tested): Python's OpenCV 5.1 decodes the pictures. The ffmpeg 7.0 in
`C:\Program Files\Lian-Li\L-Connect 3\x64` lists Bink video and audio decoders; it decoded INTRON's sound, 120.560 s for
120.521 s of picture. Neither may be assumed on a player's PC.

**Windows' own codec** (tested through OpenCV's Media Foundation backend): H.264 in MP4 written and read back at 576x320,
1152x640 and 1280x960, same number of frames, PSNR 36 to 41 dB. HEVC, AV1 and VP9 may need a Store extension (from memory).
Windows N has no Media Foundation without a feature pack (from memory).

## Movies: decoding with the game's own Bink code
**It works** (tested; prototype in `..\work\binkdec`, `src/movies.cpp`, `AlterEcho.exe --movies`): no window, renderer, sound or
game loop. The start of the game's main thread (5612E) is replaced by: C runtime start (56DA0, 56B72, 56D77, 56D1F), memory pools
(52F50), then BinkOpen from memory (flags 0x04000000, and 0x4000 after 19B760(0, 0) for no sound), BinkDoFrame, BinkCopyToBuffer,
BinkNextFrame. DoFrame and NextFrame must be the original bodies (`GUEST_ORIG`): the port's hooks hold frames back to keep time.

Against OpenCV's decode, frame by frame, after conversion to RGB:

| Movie | Frames | PSNR min / mean / max | Largest difference of 255 |
|---|---|---|---|
| pounce_NTSC, 288x160 | 83, all | 48.3 / 49.2 / 50.1 dB | 3 |
| INTRON, 640x480 | the first 300 | 51.4 / 52.6 / 54.5 dB | 19 |

The decoding itself is exact: in Bink's own planes (brightness, V, U) all 83 and 300 frames equal ffmpeg's byte for byte. The
differences above come only from the conversion to RGB, and the game's own RGB is what the player sees today.
Two picture buffers take turns (+BC and +C0 in the Bink object).

**All 58 movies decode to the end:** 53,488 frames in 170 s with the copy, 4 threads' share of the E-cores, none left out.
The largest file (L2_MUS_N, 125 MB) fits in guest memory whole.

| Movie, one thread | Decode only | Decode and copy | With a raw file written |
|---|---|---|---|
| INTRON, 1500 frames | 1748 fps | 637 fps | 211 fps |
| ATTRACTN 720x480, 1500 frames | 1150 fps | 422 fps | 162 fps |

Measured on P-cores of an i9-12900K. Decoding takes no time worth counting beside the upscaling.

## HD movie files: what the renderer can rely on
Written by the launcher (`launcher/src/core/hd_movies.cpp`), never by the game. The two sets are separate installs, and a folder
appears all at once when its set is complete:

| Folder beside the exe | Movies | Size |
|---|---|---|
| `movies\hd_moves` | the 45 of 288x160 | x4, 1152x640 |
| `movies\hd_films` | INTRON, ENDGAMEN, SYNCHN, TD_TUTOR and ATTRACTN; not the 8 in Extras (user, 25 Dec) | x4, 2560x1920 and 2880x1920 (x2 before 28 Dec 2026) |

**Name:** `<key>_<movie>.mp4`, for example `d7802435e3a2f74e_pounce_NTSC.mp4`. Only the 16 hex digits count. The key is `MovieKey`
in `src/common/movie_key.h`: FNV-1a (64 bit) of the .bik file's first 4096 bytes. All 58 keys differ (tested). At BinkOpen (19B990)
the bytes are at the first argument with flag 0x04000000 (from memory, the small ones), else that is the file's path.
`movies\work_moves` and `movies\work_films` hold unfinished work: never read them.

**`manifest.txt`** in each folder, first line `Alter Echo HD movies 1`, then a line a movie:
`<key> <frames> <width> <height> <rate> <rate divisor> <bytes> <file>`. Use a movie only when its file has that many bytes.

**Frames and time**
- The MP4 has exactly the Bink movie's frames, in order, none doubled or left out. HD frame n (from 0) belongs to Bink's current
  frame n + 1 (+C). The HD size is a whole multiple of the original's, without borders.
- The rate is the Bink file's own (+14 / +18): 30, 25, 29.97 and one of 4548600/151771. Frame n is at n x divisor / rate seconds.
  From a sample's time (100 ns units) n = round(time x rate / (divisor x 10^7)); round, do not cut off.
- **Show by frame number, never by the MP4's time.** The View Moves screen steps at 1/29.97 s whatever the rate, and a late film
  skips frames. Bink stays the clock.
- H.264 High, progressive, no B-frames: samples come in display order. At least every 15th frame stands alone, so a jump decodes 14
  frames more at most. No sound track.
- Colours: decode to NV12; BT.709, 16 to 235. The movie's own frame is RGB, so convert to full range RGB before use.
- No file, a wrong size, or a frame not ready in time: draw the original frame.

**Tested** on two small movies and the first 300 frames of INTRON, installs stopped halfway and gone on with: every frame there, times
exact, pieces joined without a seam in the numbering.

| Movie | Frames | Rate read back | Bit rate | Shrunk again, against the original |
|---|---|---|---|---|
| pounce_NTSC | 83 | 30.0000 | 4.9 Mbit/s | 33.6 dB, worst 32.4 |
| madSpark_NTSC | 42 | 29.9700 | 3.0 Mbit/s | 34.4 dB, worst 33.2 |
| INTRON, the first 300 | 300 | 29.9700 | 10.3 Mbit/s | 34.0 dB, worst 31.2 |

About 7 frames a second for both sizes (RTX 3080, E-cores). By that the small ones take some 10 minutes and 80 MB, the five films
(12,703 frames) about half an hour and 450 MB; neither set was made whole.

**Films at x4** (29 Dec 2026): a 4K picture shows one original pixel on 4.5 screen pixels, so x4 leaves 1.1. The first 150 frames of
each film, through the launcher and in place of an x2 set: 750 frames in 400 s with 4 processor threads, 82 MB. By that all five take
nearly two hours and 1.4 GB. Side by side at 4K the step from the original to x2 is the large one, x4 is a little crisper, and more
would not show. ATTRACTN, the largest (2880x1920), played for 20 s in a 4K picture with the caps at 60 and 240 fps: the game shows 30 a
second in films, the longest frame was 38 ms with the HD film and 40 ms without, the first HD frame was ready after 135 ms, and the
graphics memory differed by at most 105 MB. Installed x2 films are offered as an update and stay until the new ones are done.

## HD movies in the game
Setting `hd_movies` (app::Settings, on by default; PC Settings > Graphics > "HD movies", greyed out without files).

| File | Part |
|---|---|
| `src/game/hd_movies.cpp` | hooks 19B990, 19DBC0, 19DA00, 19C900: which movie is open, and which frame was copied to which address |
| `sdk/runtime/gpu/movies.*` | manifests, the decoder threads, and `Find`: the picture that belongs to an address now |
| `d3d11.cpp`, `d3d12.cpp`, `vulkan.cpp` | `LatchMovieFrame`: draws it in place of the linear texture or target at that address |

- **Bink stays in charge** of time, sound, skipping and the end. The number of a copied frame is +10 (the last one decoded) - 1.
- **Decoding:** a thread a movie, Media Foundation loaded at run time, on the GPU's video decoder when there is one. NV12 is read back
  and turned into full range BGRA; Y = 16 without colour gives exactly 0. It keeps 8 frames ahead; a jump of more than 20 seeks.
- **Loops:** the small movies are opened twice for the blend. Both share one decoder, which keeps the first 24 frames.
- **Never a wrong frame:** `Find` compares a sample of the bytes at the address with those copied there. Anything else there, a frame
  not ready, or a file that is missing, short or broken: the original picture. The game never waits.
- **Limit:** a file of the right size with damage inside shows what the decoder makes of it.
- **Addresses:** the game locks its textures at F0000000 (write-combining), the renderers know them at 80000000.
- **CPU decoder:** without Media Foundation's low latency mode, in which its frame times are wrong.
- **Hooks bind when the code DLL is linked.** An old DLL beside a new exe plays the original movies.
- **BinkDoFrame's hold** (`sdk/runtime/xdk/bink.cpp`) leaves out movies stepped with BinkGoto. That one decodes every frame up to its
  target, so holding each back for its time brought View Moves down to 1 to 2 fps, HD files or not.

**Seen in the game** (tested; stand-in files with their frame number in the picture): on all three renderers a full-screen film and
View Moves with its loop blend, in the original's place and size; on through a change of renderer, resolution, render scale and MSAA.
In 6 of 6 memory snapshots of View Moves the game's frame was the one on screen. The upscaled INTRON (300 frames) goes on with the
original picture after its last one. A full-length upscaled film was not made or tried.

| Late frames at 4K, 60 fps cap, 5 s at a time | D3D11 | D3D12 | Vulkan |
|---|---|---|---|
| film running, with and without HD files | 0 % | 0 % | 0 % |
| View Moves, without / with HD files | to 0.3 / 0.3 % | to 0.7 / 0.7 % | to 0.3 / 0.3 % |
| the 5 s in which the film opens, without / with | 1.0 / 0.6 % | 1.3 / 1.0 % | 0.7 / 2.0 % |

**Decoder** (tested outside the game, GPU and CPU): right frame number for every frame; after the first 0.1 to 0.7 s, when the original
shows, none late in the loops. **Black:** Y = 16 gives 0, but INTRON's letterbox bars reach 2 of 255, and 6 beside the picture: that is
in the file.

## Movies: the export mode
`AlterEcho.exe --instance 8 --export-movie <name.bik> <first frame> <frames, 0: all> <folder>` (`src/game/movie_export.cpp`) writes
`000000.png` and so on, the number the frame's own from 0. It opens no window and ends by itself; `movie`, `frame`, `done` and `error`
lines go to standard output, and the exit code is 0 only after `done`. It takes the place of main() (52E20), reads the movie through
the port's own files, a disc image included, and puts the console's hard disk in `<folder>\hdd`. `--instance` keeps its log apart.
Frames ahead of the first are decoded too, about 1 ms each. When the game code DLL is missing it is built first, with its window.

## Movies: upscaling trial
83 frames (2.8 s) of `pounce_NTSC` and 10 frames of INTRON, RTX 3080, another upscaling job running beside it.

| Model | 83 small frames | 10 frames of 640x480 |
|---|---|---|
| realesr-animevideov3 x2 | 3.2 s | 2.7 s |
| realesr-animevideov3 x4 | 7.5 s | not run |
| realesrgan-x4plus x4 | 13.7 s | 12.1 s |

- **animevideov3 is the better one:** it smooths the jagged edges and drops the specks. x4plus keeps both, and they jump from
  frame to frame. animevideov3 loses a little cloth and wall grain.
- **Flicker:** three frames side by side show none with animevideov3. The mean change from frame to frame is 8.9, against 8.7
  for the same frames enlarged plainly. Not watched in motion, and only one movie measured.

**All 53,488 frames, worked out from these short runs, so rough:**

| Choice | Time, this GPU | Finished files |
|---|---|---|
| animevideov3 x2 for all | 2.5 to 4 h | 2 to 3 GB at 10 to 12 Mbit/s |
| animevideov3 x4 for all | 7 to 9 h | about 9 GB at 40 Mbit/s |
| x4plus x4 for all | 9 to 17 h | about 9 GB at 40 Mbit/s |
| animevideov3 x4, small ones only | about 7 min | 0.4 GB at the trial's 22 Mbit/s |

The bit rates of the first three rows are assumptions; the trial's x2 frames used 41 Mbit/s with OpenCV's default. Loose
PNG frames would need about 55 GB at x2 and 170 GB at x4, so work in batches of a few hundred and delete them.

## Sounds: facts
**XVAG** (tested; header big-endian, 80 bytes, then data): version at 4 (2), data size at 12, rate at 16, name at 32
(always `F:\Maculous\OD`), length in seconds as a float at 48, four more floats or words at 52 to 67, all 0.
- The data is mono Xbox ADPCM: 36-byte blocks, 64 samples each. `1khzBeep.xvg` decodes to 999.9 Hz, which proves rate and codec.
- The length field is short by 1/64 in every file: it counts 63 samples a block.
- One file is really a WAV (`odbtemp_file_JasonTestSound.xvg`); the loader (1421D0) refuses it.
- **The levels carry their own copies:** 11,993 `XVAG` blocks in 54 level files, 682 different sounds, each byte for byte one of
  the 979 in `xvg`. A replacement by file name would therefore miss them.
- **The game plays a little more than the file holds** (tested on 115 sounds in two levels): it rounds the size up to 64 bytes and
  plays the whole blocks of that. 429 of the 979 get one block more, all zero, 5.8 ms of silence. A hash must cover it.

**XMU** (tested; little-endian): `XMU `, 0, `FRMT`, 2024 bytes of format (rate at 16, channels at 20, bits at 21, a 0 or 1 at 22
that the loader does not use), `DATA` and size at 2040, data from 2048: stereo Xbox ADPCM, 72-byte blocks, 48 kHz.
1,165 files, 3.24 hours: 77 are music (`MUS*`, 419 MB), the others mostly speech.
- `EndCin_671a_untilthenmy.xmu` is mono, but the game opens every stream as stereo (144370). It would play wrongly, on the console too.

**Loops, lip-sync:** neither format holds loop points in use or any lip-sync data, and nothing in the executable's text names
it. Looping is a flag of the sound's table entry and repeats the whole sound (read).

**Decoded** (tested, not listened to):

| File | Rate, channels | Length | Peak | RMS |
|---|---|---|---|---|
| L09_A7_Boss_Growl1.xvg | 44100, 1 | 3.521 s | -0.3 dB | -7.5 dB |
| 3dLaser1.xvg | 11025, 1 | 1.956 s | -0.6 dB | -20.5 dB |
| Echo_NevinFX.xmu | 48000, 2 | 2.395 s | 0.0 dB | -11.9 dB |
| MUS_L03_A5_Main_4.xmu | 48000, 2 | 256.2 s | -0.1 dB | -11.0 dB |

**What there is to gain:** the 965 effects at 11,025 Hz have nothing above 5.5 kHz, so they gain most. In a sample of 40 music
and 40 other files, XMU has sound up to 24 kHz: only ADPCM noise could be cleaned there. INTRON's movie sound stops at about 16 kHz.

**In the game** (read):

| Address | Role |
|---|---|
| 6F130 | finds or loads a sound by name, 900 entries of 0x68 bytes: rate +E, data +14, size +18, name +30 |
| 14249E | loads an XVAG, from its file or out of the level file |
| 143540 | plays one: IDirectSoundBuffer_SetBufferData with the data, then Play |
| 143670, 143900 | pitch from the rate: 4096 x log2(rate / 48000) |
| 142A70, 144370 | open an XMU stream, always 2 channels at 48 kHz, 3 at a time |

**The port's mixer** (`sdk/runtime/xdk/dsound.cpp`, read) runs at 48 kHz in float and resamples each voice, so 44.1 and
48 kHz sources work: three effects are 44.1 kHz already. It reads 8 and 16 bit PCM and Xbox ADPCM from guest memory.

## Plan
**Video**
1. to 4. Showing them: built, see "HD movies in the game" below.
5. **Making them:** built, see "HD movie files" and "the export mode" above. Batches of 240 frames: decode, upscale, encode, delete.
   A stopped install keeps each finished batch as a small MP4 in `movies\work_...` and goes on from there; the batches are then joined
   without encoding again.

**Audio:** built, see "HD audio" below. Leave XMU and movie sound alone unless a listening test shows a gain.

**Methods for the missing high frequencies.** All from memory, none downloaded or checked, licences included:

| Method | Licence | Size | Without Python |
|---|---|---|---|
| Plain signal processing in C++: copy the upper band an octave or two up, shape it, add noise | ours | none | yes |
| AP-BWE, bandwidth extension trained on speech | MIT | some 100 MB | likely, after export to ONNX |
| AudioSR, diffusion model for speech, music and effects | MIT code, weights unclear | several GB | hardly; slow, needs PyTorch and a strong GPU |

The first is built. It costs nothing to ship and gives the others something to beat. Effects are not speech, so AP-BWE may
not suit them.

## HD audio
**Files:** WAV files in `sounds\replacement\` beside the EXE, or in folders in it. The name ends in 16 hex digits, the FNV-1a hash
of the ADPCM data as the game's buffer holds it, for example `3dLaser1_75f2b0014ed8281e.wav`. Mono, 16 bit or 32 bit float, exactly
4 times the samples. The mixer does not look at the file's rate: the game gives every buffer 11 kHz and sets the sound's own by
pitch. Of two files for one sound the first by path counts; the launcher's are in `~hd`, last.

**The mixer** (`sdk/runtime/xdk/dsound.cpp`) loads them all once, on a thread of its own, when the game starts DirectSound. The
lookup is at Play, not at SetBufferData, which does nothing when a new sound lies at the last one's address with the same size.
Position, loops, pitch and events are still counted in the original's samples. A sound whose file is missing, broken, of the wrong
length or not loaded yet plays as before. A capture's `voices.txt` says "replaced" (F4), and a capture mixed again uses the files.

**Making them** (`launcher/src/core/hd_audio.*`): every sound at 11 and 22 kHz. Band-limited resampling, then the band from half the
old rate up to 16 kHz: the octave below copied up, part of it turned to noise with the same rise and fall, 10 dB down and 12 dB an
octave steeper, less for tones and for the codec's noise. Peaks past full scale are kept, in a float file.

**Numbers** (tested; `launcher/tests/hd_audio_tests.cpp`, folder `..\work\hdaudio`):

| What | Result |
|---|---|
| 975 of 978 different sounds made (three are 44.1 kHz) | 7 s, 196 MB on disk, 107 MB in memory, all of the right length |
| change below 5 kHz (of 11), against the sound there | -98 dB in the middle, -88.5 dB at worst |
| level of the whole sound | +0.02 dB in the middle, -0.09 to +0.71 |
| new band against 28 real 48 kHz recordings cut to 12 kHz | 6 dB low at 6 to 8 kHz, 8 at 8 to 11, 11 at 11 to 16; single moments up to 15 dB high |
| loading | 0.3 to 1.5 s on its own thread; a lookup 5 us on average, 70 us at most |
| two 30 s captures, old mixer against new without files | the same bit for bit, also with a pack of broken files |
| the same with the files | whole level +0.05 dB; +2 dB at 4 to 5 kHz, +4 to +5 at 8 to 11; every position in `voices.txt` the same |

The +2 dB below 5 kHz are not in the files: the console's resampler dulls the top of an 11 kHz sound, and less so at 44 kHz.
Nobody has listened to it yet.

## Open questions
- `EndCin_671a` is likely never played: no level, scene or other media file nor the executable names it. The ending scene
  (`L09_A9_C3.ccf`) names `EndCin_671_untilthenmy`, without the a.
- For the user: which audio model may be downloaded and tried, and is about 3 hours for the big movies acceptable?

## Films and scenes without black bars (2026-12-25)
- `src/game/movie_buttons.cpp`: the picture's place in each film is in a table by frame count; 6A200's rectangle is changed so it fills the screen.
- Story scenes: 115930 draws the bars; flag 1E7B74 is set during it. Their subtitles (14A240) get the game's drop shadow then, as they are
  over the picture. `movie_bars = true` brings all of it back.
- The launcher makes HD versions of the films shown in play only, not of the Extras (`Wanted` in `launcher/src/core/hd_movies.cpp`).
