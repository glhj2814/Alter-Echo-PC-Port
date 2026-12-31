// The port's own settings that app::Settings has no room for, kept in the same settings file by GameInfo::load and save.
// Read by several threads.
#pragma once
#include <atomic>
#include <cstdint>

namespace pc {

struct Number {
    const char* key;
    std::atomic<uint32_t>& value;
    uint32_t fallback, lowest, highest;
};
struct Flag {
    const char* key;
    std::atomic<bool>& value;
};

inline std::atomic<uint32_t> g_vibration{100};                  // percent of what the game asks for
inline std::atomic<uint32_t> g_dead_left{0}, g_dead_right{0};   // percent of a stick's travel
inline std::atomic<uint32_t> g_camera_speed{100};               // percent: the right stick, scaled
inline std::atomic<uint32_t> g_mouse_speed{100};                // percent
inline std::atomic<uint32_t> g_volume{100};                     // percent
inline std::atomic<uint32_t> g_button_pictures{0};               // 0 by the controller in use, 1 Xbox, 2 PlayStation
constexpr uint32_t kUsualView = 85;                               // degrees, the game's own
inline std::atomic<uint32_t> g_modern_controls{1}, g_modern_camera{1};  // 0 the original's
inline std::atomic<uint32_t> g_camera_speed_y{100};             // percent, the Modern camera's
inline std::atomic<uint32_t> g_camera_distance{1};              // 0 near, 1 normal, 2 far
inline std::atomic<uint32_t> g_field_of_view{kUsualView};
inline std::atomic<uint32_t> g_dilation_speed{85};               // percent of the console's Time Dilation
inline std::atomic<uint32_t> g_ultrawide{1};                    // 0: 16:9 on a wider screen, black at the sides
inline std::atomic<bool> g_invert_x{false}, g_invert_y{false}, g_swap_sticks{false}, g_mouse_camera{false};
inline std::atomic<bool> g_mute_background{false}, g_frame_rate{false}, g_movie_bars{false};  // all off by default

inline const Number kNumbers[] = {
    {"vibration_strength", g_vibration, 100, 0, 100},   {"left_dead_zone", g_dead_left, 0, 0, 50},
    {"right_dead_zone", g_dead_right, 0, 0, 50},        {"camera_sensitivity", g_camera_speed, 100, 25, 200},
    {"mouse_sensitivity", g_mouse_speed, 100, 25, 300}, {"master_volume", g_volume, 100, 0, 100},
    {"button_pictures", g_button_pictures, 0, 0, 2},
    {"modern_controls", g_modern_controls, 1, 0, 1},    {"modern_camera", g_modern_camera, 1, 0, 1},
    {"camera_sensitivity_y", g_camera_speed_y, 100, 25, 200}, {"camera_distance", g_camera_distance, 1, 0, 2},
    {"time_dilation_speed", g_dilation_speed, 85, 50, 100}, {"ultrawide", g_ultrawide, 1, 0, 1},
    {"field_of_view", g_field_of_view, kUsualView, 70, 110},
};
inline const Flag kFlags[] = {
    {"invert_camera_x", g_invert_x},           {"invert_camera_y", g_invert_y},
    {"swap_sticks", g_swap_sticks},            {"mouse_camera", g_mouse_camera},          {"mute_in_background", g_mute_background},
    {"show_frame_rate", g_frame_rate},        {"movie_bars", g_movie_bars},
};

// ultrawide.cpp: the shape of a level's picture, wider than 16:9 on such a screen, and the one all else is drawn for
float FrameAspect();
float MenuAspect();

// the settings the audio output follows
void ApplyVolume();
// every setting of the port's own, the bindings too
void ResetOptions();

}  // namespace pc
