#pragma once
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#include "app/game_info.h"
#include "app/presets.h"

// the host side: window, settings
namespace app {

enum class DisplayMode : uint32_t { Fullscreen, Borderless, Windowed };
inline constexpr uint32_t kFpsCapRefresh = 1;  // fps_cap: the monitor's refresh rate

// what draws the frame
enum class Renderer : uint32_t { D3D11, D3D12, Vulkan };
inline const char* RendererName(Renderer r) {
    if (r == Renderer::D3D11) return "Direct3D 11";
    return r == Renderer::Vulkan ? "Vulkan" : "Direct3D 12";
}
// of the installed ones: the one the launcher marks as the first (renderers\default.txt), else Vulkan on Wine and Proton,
// Direct3D 12 where it runs, else Direct3D 11
Renderer DefaultRenderer();

// smooths the finished 3D picture, before the display, texts and menus are drawn over it
enum class PostAA : uint32_t { Off, Fxaa, Smaa };
// a picture drawn smaller than it is shown. FSR 1 brings a render_percent under 100 to size, Off stretches it; FSR 3 (where
// Fsr3() says so, elsewhere FSR 1) has sizes of its own for the 3D picture, kUpscalingPart
enum class Upscaling : uint32_t { Off, Fsr1, Fsr3Quality, Fsr3Balanced, Fsr3Performance, Fsr3Native };
constexpr uint32_t kUpscalings = 6, kUpscalingsPlain = 2;  // all, and those every renderer has
constexpr const char* kUpscalingNames[kUpscalings] = {"Off", "FSR 1", "FSR 3 Quality", "FSR 3 Balanced", "FSR 3 Performance",
                                                      "FSR 3 Native"};
constexpr float kUpscalingPart[kUpscalings] = {1, 1, 0.67f, 0.59f, 0.5f, 1};  // of the size shown, a side
// the ray tracing settings, where gpu::g_can_ray_trace
enum class RayTracing : uint32_t { Off, Low, High, Path };  // Path: ray_bounce alone

struct Settings {
    std::string monitor;  // a Monitor::device, empty for the primary
    DisplayMode display_mode = DisplayMode::Borderless;
    uint32_t width = 0, height = 0;  // 0 is the desktop mode
    uint32_t render_percent = 100;   // of the output height
    uint32_t fps_cap = 60;           // 0 unlimited, kFpsCapRefresh the monitor's refresh rate
    uint32_t colour_blind = 0;       // 0 off, 1 protanopia, 2 deuteranopia, 3 tritanopia
    bool vsync = true;
    bool hdr_output = true;          // HDR10 on a display with Windows HDR on
    uint32_t msaa = 0;               // samples a pixel, 0 off
    bool msaa_alpha = false;         // with msaa: edges cut out of textures too
    bool msaa_shading = false;       // with msaa: every sample shaded, not only the edges
    uint32_t ssaa = 100;             // percent a side: 100 off, 150 or 200 drawn that much larger and averaged
    PostAA post_aa = PostAA::Off;
    Upscaling upscaling = Upscaling::Fsr1;
    bool frame_generation = false;               // a made up frame between two drawn ones, where gpu::kCanGenerate
    RayTracing ray_tracing = RayTracing::Off;    // ambient occlusion: shade where surfaces meet
    RayTracing ray_shadows = RayTracing::Off;    // the characters' shadows, in place of the title's shadow pictures
    RayTracing ray_bounce = RayTracing::Off;     // light and colour from the surfaces around
    RayTracing ray_glow = RayTracing::Off;       // light from beams, shots, sparks and other effects
    uint32_t aniso = 0;              // 0 off
    Renderer renderer = DefaultRenderer();  // one that fails to start, or loses the GPU, gives way to the others
    bool custom_textures = true;     // images in textures\replacement\ beside the exe replace the game's
    bool hd_movies = true;           // MP4 files in movies\hd_moves\ and movies\hd_films\ replace the movies' picture
    bool dump_textures = false;      // each texture once into textures\dumps\ beside the exe
    uint32_t texture_dump_format = 0;  // 0 PNG, 1 DDS
    bool async_shaders = true;         // draws wait for new shaders off the render thread, settings file only
    bool mods = true;                  // folders in mods\ beside the exe replace the game's files, read at the start
    bool pause_on_focus_loss = true;   // the game and its sound stop while the window is in the background
    uint32_t audio_output = 0;         // audio::kOutputAuto, Stereo, Surround or Mono
    presets::Preset preset = presets::Preset::Automatic;  // what set antialiasing, filtering, render_percent, fps_cap and HD
    std::string join_ip;                   // co-op: a host past the LAN the system link search also asks
};

Settings& Get();
void Load();
void Save();
void LogSettings();  // every setting, as the settings file has them
void LogSystem();    // the machine and the settings, at a run's start
void ApplyDisplay();  // any thread
// graphics_preset.cpp, any thread. None of these saves; Save itself turns the preset to Custom when a setting it made was changed
void ApplyPreset(presets::Preset p);   // Custom leaves the settings as they are
void RefreshPreset();                  // after a change of monitor or resolution: Automatic and Ultra's rate again
uint32_t SteadyRate();                 // with Ultra the frame rate this PC holds, else 0
uint32_t FrameCap();                   // main.cpp: the frames drawn in a second at most, 0 without a cap
uint32_t RefreshCap();                 // main.cpp: what kFpsCapRefresh stands for now, 0 if Windows doesn't say
presets::Preset AutomaticPreset();     // what Automatic stands for on this PC
void SetAa(const presets::Aa& aa);
int AaIndex();                         // in presets::AaChoices(), -1 for a mix of the player's own
void StepAa(int step);                 // over the choices this graphics card has
struct Mode {
    uint32_t width, height;
};
Mode Desktop();
Mode Output();
Mode CachedOutput();  // Output, cheap enough to ask every frame
struct Monitor {
    std::string device;  // \\.\DISPLAY1
    int number;          // Windows' own number for it
    Mode desktop;
    bool primary;
};
std::vector<Monitor> Monitors();               // the connected ones in number order, never empty
void* FindMonitor(const std::string& device);  // HMONITOR, the primary for empty or an unplugged one
float RenderScale(uint32_t guest_height);
// FSR 3 is chosen and this renderer has it. render_percent and ssaa then count for nothing
bool Fsr3();
Upscaling UsedUpscaling();  // FSR 1 where FSR 3 is chosen and isn't there
void StepUpscaling(int step);  // over those this renderer has
// the output is 3:2 or wider: the console reports a widescreen TV and the frame is shown 16:9, else 4:3 as on a 4:3 TV
bool Widescreen();
// any thread: the shape the frame is shown at, GameInfo::frame_aspect, else the console's 16:9 or 4:3
float FrameAspect();

std::filesystem::path ExeDir();
// HICON of <name>.ico beside the exe (the launcher makes it from the player's game), else the exe's own; null without either
void* GameIcon(bool small_size);
// the game in assets (game_files.cpp): its folder and this executable's xbe, from the extracted files or a disc
// image (.iso), which it mounts as D:; false after telling the player what is missing
struct GameFiles {
    std::filesystem::path dir;
    std::vector<uint8_t> xbe;
};
bool FindGame(GameFiles& game);
std::string Sha1(const std::vector<uint8_t>& data);  // lower case hex
// The setting's renderer is installed. Else the player is told, and an installed one takes its place, also in the settings;
// false when there is none and the game cannot start (renderers.cpp)
bool CheckRenderer();
// the recompiled code, <exe>.dll, built from the game in assets when missing or out of date (game_code.cpp) and
// loaded; false after telling the player why the game cannot start, or when they chose not to start it yet
bool PrepareGameCode(const GameFiles& game);
int Instance();  // --instance N on the command line, 0 without: a second copy on this PC for system link tests
void* Window();  // HWND
// boot splash: GameInfo::splash .bmp or .png beside the exe, up before the game window
bool OpenSplash();        // window thread, at launch; false without one, and the game window opens at once
void SplashFirstFrame();  // the game's first Swap: waits out the splash's minimum, then opens the game window
void CloseSplash();       // window thread
void OpenGameWindow(bool apply = true);  // any thread but the window thread's; returns once the window is up
// relaunched: the previous instance keeps its window up until this one has shown its first frames (handover.cpp)
bool StartHandover();   // window thread, at launch; true: the game window starts hidden
bool HandingOver();
void FinishHandover();  // any thread but the window thread's: opens the game window, lets the old instance go

// held around ImGui: the window thread's messages and the renderer's frame
std::recursive_mutex& UiLock();

// sleeps out the rest of the frame for the fps cap
void Pace();
void WaitForFocus();  // the title's thread, before a present: pause_on_focus_loss

}  // namespace app
