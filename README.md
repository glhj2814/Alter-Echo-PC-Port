<p align="center"><img src="docs/images/banner.svg" alt="Alter Echo, unofficial PC port" width="100%"></p>

# Alter Echo - Unofficial PC Port

<p align="center"><img src="docs/images/badge_windows.svg" alt="Windows 10 and 11" height="32"> <img src="docs/images/badge_directx.svg" alt="DirectX 11 and 12" height="32"> <img src="docs/images/badge_vulkan.svg" alt="Vulkan" height="32"> <img src="docs/images/badge_4k.svg" alt="4K" height="32"></p>

An unofficial native PC port of the original Xbox version of Alter Echo, with extended graphics options and other enhancements.
It is a fan project, not connected with the game's makers or publisher.

**Coming in the future: Linux and Steam Deck.** The port runs on Windows for now.

<p align="center"><b><a href="#installation">Installation</a> &nbsp;·&nbsp; <a href="#features">Features</a> &nbsp;·&nbsp; <a href="#system-requirements">System Requirements</a> &nbsp;·&nbsp; <a href="#building">Building</a> &nbsp;·&nbsp; <a href="#credits">Credits</a> &nbsp;·&nbsp; <a href="LICENSE.md">Licence</a></b></p>

> [!NOTE]
> This project does not include any game assets. You must provide the files from your own legally acquired copy of the game to install or build.

> [!IMPORTANT]
> Work in progress. The game boots, plays its movies and runs its levels, but it has not been played through.

<p align="center"><img src="docs/images/section_installation.svg" alt="" width="100%"></p>

## Installation

- Download `AlterEcho.zip` from the [latest release](https://github.com/glhj2814/Alter-Echo-PC-Port/releases/latest) and unpack it into a folder of its own.
- Run `AlterEchoLauncher.exe`. Its setup asks for your own copy of the game (the `.iso`, or the folder with the extracted files), checks it and lets you choose the renderer. The game stays where it is, or the launcher copies it into the `assets` folder.
- Under HD extras, choose whether to add HD textures, HD movies and HD sounds. All are optional and can be added or removed later.
- Press Play. The first start compiles the game's code for your PC, this only happens once and needs 1 GB of free space. It uses three quarters of the processor threads, `AlterEcho.exe --jobs 4` limits it to four compilers.
- Settings are in the launcher, in the game's own Options and pause menus, and in the Settings overlay, which is opened with F10 by default.

<p align="center"><img src="docs/images/section_features.svg" alt="" width="100%"></p>

## Features

The same moment twice: with the original's resolution and textures, and with this port's enhancements.

<p align="center"><img src="docs/images/before_after_level.jpg" alt="A fight at 640x480 with the original textures, and at 1440p with HD textures and anti-aliasing" width="100%"></p>
<p align="center"><img src="docs/images/before_after_first_level.jpg" alt="The first level at 640x480 with the original textures, and at 1440p with HD textures and anti-aliasing" width="100%"></p>
<p align="center"><img src="docs/images/before_after_ultrawide.jpg" alt="The original 4:3 view, and the ultrawide view" width="100%"></p>

### Display
- **Monitor** - Picks the monitor the game shows on, for Fullscreen and Borderless (and where Windowed opens). Lists every connected monitor by its Windows number and desktop resolution.
- **Display Mode** - Switch between Fullscreen, Borderless and Windowed.
- **Resolution** - Defaults to your desktop resolution, replacing the original 640x480 resolution.
- **Render Resolution** - Renders the game at 20% to 200% of the output resolution, allowing supersampling or downscaling independent of the window size.
- **Upscaling** - AMD FSR 1 sharpens the picture at a lower render resolution, with every renderer. AMD FSR 3, with DirectX 12, also smooths edges and keeps the display and texts at full resolution, from Quality to Performance or as anti-aliasing alone.
- **Frame Generation** - Shows a made up frame between two drawn ones, by AMD FSR 3. Works on graphics cards of every maker, needs DirectX 12.
- **Ultrawide View** - On screens wider than 16:9, up to 32:9, levels and story scenes fill the screen and show more at the sides. The display stays in the middle.
- **V-Sync** - Reduces screen tearing.
- **HDR Output** - Enables HDR10 output on displays with Windows HDR turned on, detected automatically. Highlights extend up to the display's peak brightness.
- **Max Frame Rate** - Caps the frame rate to your monitor's refresh rate or a custom value, or removes the cap entirely.
- **Movie Black Bars** - Movies and story scenes fill the screen. This brings back the console's black bars.
- **Colour Blind Mode** - Adjusts the colours for Protanopia, Deuteranopia or Tritanopia.

### Graphics
- **Renderer** - The first setup looks at your PC, recommends DirectX 12, DirectX 11 or Vulkan and installs only the one you choose. The launcher's Graphics page changes, adds or removes one later; with more than one installed, the game's own panel switches between them while it runs.
- **Graphics Preset** - Automatic picks settings for your graphics card, processor, resolution and refresh rate. Low, Medium, High, Ultra and Max set them for you; changing one by hand makes it Custom. The launcher shows what it recommends and why.
- **Anti-aliasing** - One list from fast to slow: FXAA, SMAA, MSAA 2x to 8x, MSAA with SMAA, SGSSAA and SSAA. Text stays sharp.
- **Ray Tracing** - Shading where surfaces meet, shadows of characters, light bounced between surfaces and light from effects, each Off, Low or High, off by default. Bounced light can also be path traced, over several surfaces. Needs DirectX 12 and a graphics card with DXR 1.1.
- **Anisotropic Filtering** - Forces the selected anisotropic filtering level on all textures.

### Textures
- **Texture Replacement** - Replaces the game's textures with the .dds or .png images in the textures\replacement folder beside the exe.
- **Texture Dumping** - Saves every texture the game uses into the textures\dumps folder beside the exe.
- **Dump Format** - Choose between PNG or DDS, which keeps the original compression and mipmaps.

### Mods
- **Mods Folder** - Each folder in `mods` beside the exe can replace files, textures and sounds of the game without changing the game. How to make one is in [docs/mods.md](docs/mods.md).

### Controller
Supports Xbox, PlayStation and Switch controllers, with hot plugging and rumble.

- **Control Scheme** - Modern keeps every button the same in all three forms: RT attacks or fires, LT blocks, turns invisible or absorbs bullets, LB and RB morph. In the gun form the D-pad changes guns, and in a gun node the right stick aims. Original is the console's layout.
- **Camera** - Modern turns freely with the right stick or the mouse, comes back behind you as you run on, keeps clear of walls and has a distance and a field of view of your choice. The mouse leaves it where you point it. Original is the console's.
- **Time Dilation Speed** - How fast the grid and its attacks run, from 50 to 100%. 100% is the original speed, 85% is the default and gives you more time for each press.
- **Invert Camera X, Y** - Turns the camera's directions round, in play as well as in the gun form.

- **Button Pictures** - The game shows the buttons of today's Xbox or PlayStation controllers, by the one in use, or the
  keys while you play with the keyboard. PC Settings, Controls can hold it to one of them.

### Story scenes
- **Skip** - Press any button, key or mouse button while a story scene or a story movie plays and Skip shows in the corner with the
  button you pressed. Hold it for half a second to skip. The game then goes on as if you had watched it.

### HD textures, movies and sounds
Optional installs in the launcher. They are made on your PC from your copy of the game, which takes a while: about 20 minutes for the textures and one to two hours for the movies. The sounds get the high tones that the console's compact files leave out, made up from the ones they have. The textures come in two sizes, for 1440p and for 4K, and the launcher recommends one for your PC; an older set can be updated there. The movies are the ones shown in the game; the making-of videos in Extras stay as they are.

### General
- **Automatic Updates** - The launcher looks for a new release on GitHub when it starts, checks the download against its published SHA-256 and installs it, never while the game runs. Settings, saves, textures and game files stay. The Updates page can have it only tell you, or do nothing.
- **PC Settings** - All of this is in the game's own Options and pause menus. Holding Shift for a second while the game starts, or `--reset-pc-settings`, restores the defaults.
- **Quit to Desktop** - In the title menu and the pause menu.
- **Pause On Focus Loss** - Pauses the game and its sound while the window is in the background or minimized.
- **Audio Mode** - Plays in 5.1 surround, stereo or mono, picked automatically by default.

### Keyboard
W A S D left stick, I J K L right stick, arrows D-pad, Enter Menu, Tab View, Space A, F B, Q X, E Y, R RB, T LB,
Left Shift LT, Left Ctrl RT, C and V stick clicks.

<p align="center"><img src="docs/images/section_requirements.svg" alt="" width="100%"></p>

## System Requirements

### Minimum
- **OS**
  - Windows 10 64-bit
- **GPU** with support for Direct3D 12, Direct3D 11 or Vulkan 1.3

<p align="center"><img src="docs/images/section_building.svg" alt="" width="100%"></p>

## Building

### 1. Clone the Repository
Clone this repository using [Git](https://git-scm.com/).

### 2. Add the Required Game Files
Place your extracted game data files in the `assets` folder. `default.xbe` must be there, with the game's folders beside it.

### 3. Install Dependencies
Install Visual Studio 2022 with **Desktop development with C++**, **C++ Clang tools for Windows** and **C++ CMake tools for Windows** (`build.bat` offers to add the last two).

### 4. Build the Project
Run `build.bat`. The first build recompiles the game and takes a while. The exe is written to `out\build\release`.

Everything made from the game stays in `generated` and `out`: never share those folders.

<p align="center"><img src="docs/images/section_credits.svg" alt="" width="100%"></p>

## Credits

Made by glhj2814 with [Claude](https://claude.com/claude-code), Anthropic's AI model, which wrote much of the code.

Every author, tool and library is in [CREDITS.md](CREDITS.md), the licences are in [LICENSE.md](LICENSE.md).
